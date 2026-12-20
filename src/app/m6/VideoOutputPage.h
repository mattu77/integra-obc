// Configuration → "Video Output" (specs/output/outputs.md OO§5.6): the renderer's stream
// outputs — the fill and the key of the program as separate video streams (SRT or RTMP), each
// with its address, codec, encoder (hardware first), bit rate and keyframe interval. An OBC
// renderer with the `video-output` capability only (MAIN*OBC_OUTPUTS, SL§7.2): a change is
// applied at once and kept in the renderer's configuration file.
#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QPushButton;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace obc {

class CommandBackend;

class VideoOutputPage : public QWidget
{
    Q_OBJECT
public:
    explicit VideoOutputPage(CommandBackend *link, QWidget *parent = nullptr);
    QTableWidget *table() const { return m_table; }
    // The stream ids listed, in order.
    QStringList streams() const { return m_ids; }
    QString selected() const { return m_selected; }
    void select(const QString &id);
    // Adds a fill and a key stream (SRT listeners on two free-standing ports).
    void addFillAndKey();
    // Adds one stream: `protocol` srt | rtmp, `signal` fill | key.
    void addStream(const QString &id, const QString &protocol, const QString &signal, const QString &url);
    void removeSelected();
    // The question Remove asks for the selected output (a stream or a display output).
    QString removeQuestion() const;
    // Sends the edited settings of the selected stream.
    void apply();
    void reload();
    void detectEncoders();
    // A display output (OO§7): the program's fill or key on a connector of the renderer's own.
    void addDisplay(const QString &id, const QString &connector, const QString &signal);
    // Takes the selected display output's monitor from the desktop / gives it back (the
    // renderer's machine asks for the administrator's consent).
    void acquireDisplay(bool acquire);
    // The connectors of the renderer's machine: name → state (leasable, desktop, disconnected).
    QHash<QString, QString> connectors() const { return m_connectorStates; }
    void refreshConnectors();
    QComboBox *connectorCombo() const { return m_connector; }

    QLineEdit *urlEdit() const { return m_url; }
    QComboBox *signalCombo() const { return m_signal; }
    QComboBox *fillCombo() const { return m_fill; }
    QComboBox *codecCombo() const { return m_codec; }
    QComboBox *encoderCombo() const { return m_encoder; }
    QDoubleSpinBox *bitrateSpin() const { return m_bitrate; }
    QCheckBox *enabledBox() const { return m_enabled; }
    QLabel *statusLabel() const { return m_status; }
    QPlainTextEdit *encodersView() const { return m_encoders; }

signals:
    void applied(bool ok, const QString &message);
    void listed();
    void connectorsListed();

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void load(const QString &id);
    void pollStatus();
    void showValues(const QHash<QString, QString> &v);
    void showStatus(const QString &payload);
    QHash<QString, QString> edited() const;
    void send(const QString &cmd, std::function<void(bool, const QString &)> done);

    QPointer<CommandBackend> m_link;
    QTableWidget *m_table = nullptr;
    QWidget *m_form = nullptr;
    QCheckBox *m_enabled = nullptr;
    QComboBox *m_signal = nullptr, *m_fill = nullptr, *m_codec = nullptr, *m_encoder = nullptr, *m_audio = nullptr;
    QLabel *m_protocol = nullptr, *m_status = nullptr;
    QLineEdit *m_url = nullptr, *m_preset = nullptr;
    QDoubleSpinBox *m_bitrate = nullptr, *m_gop = nullptr;
    QSpinBox *m_bframes = nullptr;
    QPlainTextEdit *m_encoders = nullptr;
    QFormLayout *m_formLayout = nullptr;
    QComboBox *m_connector = nullptr;
    QLabel *m_connectorState = nullptr;
    QPushButton *m_take = nullptr, *m_give = nullptr;
    QWidget *m_connectorRow = nullptr;
    QHash<QString, QString> m_connectorStates, m_connectorNames;
    void showConnectorState();
    QTimer *m_poll = nullptr;
    QStringList m_ids;
    QString m_selected, m_type;
    QHash<QString, QString> m_have; // the selected stream's values as the renderer has them
};

// `key=value` lines of MAIN*OBC_OUTPUTS*<id> GET.
QHash<QString, QString> parseOutputValues(const QString &payload);

} // namespace obc
