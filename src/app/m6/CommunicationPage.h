// Configuration → "Communication" (specs/render/gfx-channels.md GFX§8.5): the port rows OBC's
// renderer implements, on the tabs Global and Shared Memory, GFX Port included. Toward an OBC
// Renderer (`config=communication`) each edit is sent when the field loses focus or Enter is
// pressed, then read back (E§9.3); the renderer applies it at once and saves it. Toward the
// original Viz Engine the values are read only. No other row of the original is shown.
#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTabWidget;

namespace obc {

class CommandBackend;

class CommunicationPage : public QWidget
{
    Q_OBJECT
public:
    explicit CommunicationPage(CommandBackend *link, QWidget *parent = nullptr);
    bool editable() const { return m_editable; }
    // The row of a key (GFX_CHANNEL_TCP_PORT …): its widgets (tests).
    QSpinBox *spin(const QString &key) const;
    QCheckBox *onBox(const QString &key) const; // the check box of a row that may be NONE
    QLineEdit *edit(const QString &key) const;
    QLabel *message(const QString &key) const;  // the refusal under the row
    QLabel *gfxHint() const { return m_gfxHint; }
    QTabWidget *tabs() const { return m_tabs; }
    QStringList keys() const;
    // Reads every row again.
    void reload();
    // Sends the row's value (as an edit would) and reads it back.
    void commit(const QString &key);

signals:
    void committed(const QString &key, bool ok);

private:
    struct Row {
        QString key;
        enum Kind { Port, NoneablePort, Address, Udp, Debug } kind = Port;
        QSpinBox *spin = nullptr;
        QCheckBox *on = nullptr;
        QLineEdit *edit = nullptr;
        QButtonGroup *group = nullptr;
        QComboBox *combo = nullptr;
        QLabel *message = nullptr;
        int lastPort = 0;
    };
    QWidget *addRow(QWidget *page, const QString &key, Row::Kind kind, const QString &label, const QString &tooltip, int max = 65535,
                    int fallback = 0);
    void show(Row &r, const QString &value);
    QString valueOf(const Row &r) const;
    void updateGfxHint();

    QPointer<CommandBackend> m_link;
    bool m_editable = false;
    QTabWidget *m_tabs = nullptr;
    QLabel *m_gfxHint = nullptr;
    QHash<QString, Row> m_rows;
    QStringList m_order;
    bool m_loading = false;
};

} // namespace obc
