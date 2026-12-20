// Configuration → Output Formats (specs/ui/config-output-formats.md): the
// format table, the User Defined / Fullscreen fields and Adaptive Scene Design.
// Writes go only to an engine that reports `output-format` (obc-renderer);
// toward any other engine (Viz.exe) the page is read-only.
#pragma once

#include <QWidget>

class QAbstractSpinBox;
class QButtonGroup;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

namespace obc {

class CommandBackend;

class OutputFormatsPage : public QWidget
{
    Q_OBJECT
public:
    explicit OutputFormatsPage(CommandBackend *link, QWidget *parent = nullptr);

    // In-process automation and tests.
    QTableWidget *table() const { return m_table; }
    int markedRow() const;
    void pickRow(int row);
    bool writable() const { return m_writable; }

signals:
    // A SET was answered; the values were re-read.
    void outputFormatChanged();

private:
    struct Row {
        QString name, spec, token; // token: the SUPPORTED_FORMATS entry (":4ZU3" for SD)
        int w = 0, h = 0;
        QString frequency, aspectText;
        double aspect = 0;
    };
    void read();
    void fill();
    void updateFields();
    void send(const QStringList &commands);
    void sendFieldsValue();
    void resetField(QAbstractSpinBox *box);
    QString userDefinedValue() const;

    CommandBackend *m_link;
    bool m_writable = false;
    QList<Row> m_rows;           // the rows shown, in SUPPORTED_FORMATS order
    QString m_output;            // VIDEO*OUTPUT GET
    double m_aspect = 0;         // VIDEO*ASPECT GET
    QStringList m_userDefined;   // VIDEO*USER_DEFINED GET: w h f x y
    QString m_onAir;             // FORMAT*ONAIR GET
    QTableWidget *m_table = nullptr;
    QButtonGroup *m_radios = nullptr;
    QGroupBox *m_fields = nullptr;
    QSpinBox *m_width = nullptr, *m_height = nullptr, *m_offX = nullptr, *m_offY = nullptr;
    QDoubleSpinBox *m_freq = nullptr, *m_aspectBox = nullptr;
    QLineEdit *m_preferred = nullptr;
    QLabel *m_note = nullptr;
    bool m_filling = false;
};

} // namespace obc
