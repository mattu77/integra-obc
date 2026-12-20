// Configuration → "Video Input: Live Input" (specs/render/live-inputs.md LI§2.8, §5).
// An OBC renderer with the `live-inputs` capability: OBC's own source assignment
// (live-sources.md LS§4) — one row per channel with its source, a device picker
// (CONFIGURATION*OBC_LIVEIN_DEVICES), a stream URL entry, the options, the live
// status, and Apply (the renderer applies a change at once and saves it). The
// original Viz Engine: its configuration keys CONFIGURATION*CHANNELS*LIVEIN_<n>*…
// mirrored read only.
#pragma once

#include <QPointer>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace obc {

class CommandBackend;

class LiveInputsPage : public QWidget
{
    Q_OBJECT
public:
    explicit LiveInputsPage(CommandBackend *link, QWidget *parent = nullptr);
    // The OBC page (sources) or the original's read-only mirror.
    bool obcSources() const { return m_obc; }
    QTableWidget *table() const { return m_table; }
    // The line beside Apply: the renderer's answer to the last Apply or Options change.
    QLabel *resultLabel() const { return m_result; }
    QLineEdit *sourceEdit(int channel) const;
    // Applies the rows whose source was edited (SET, then a GET of the value and the status).
    void apply();
    // Reads every channel's source and status again.
    void reload();
    // The parsed device list (path, name).
    const QList<QPair<QString, QString>> &devices() const { return m_devices; }

signals:
    // channel 0: about no channel ("Nothing changed").
    void applied(int channel, bool ok, const QString &message);

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void buildObc();
    void buildMirror();
    void readMirror(int channel);
    void pollStatus();
    void chooseSource(int channel, QWidget *anchor);
    void editOptions(int channel);

    QPointer<CommandBackend> m_link;
    bool m_obc = false;
    QTableWidget *m_table = nullptr;
    QComboBox *m_inactive = nullptr;
    QLabel *m_result = nullptr;
    QTimer *m_poll = nullptr;
    QList<QPair<QString, QString>> m_devices;
    QHash<int, QString> m_applied; // the value the renderer has
    // Mirror page.
    QSpinBox *m_channel = nullptr;
    QHash<QString, QLineEdit *> m_mirror;
};

// `{ "path" "name" } …` of CONFIGURATION*OBC_LIVEIN_DEVICES GET.
QList<QPair<QString, QString>> parseLiveDevices(const QString &payload);

} // namespace obc
