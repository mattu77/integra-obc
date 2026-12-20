// "Renderer Console" (specs/native/split/console.md SC§8, S6): the console mirror
// for a renderer on another machine — an added dock, hidden by default (N§1.1
// allows added docks), listed in the Docks menu. While it is shown the editor
// subscribes to the renderer's console (`-1 MAIN*OBC_CONSOLE SUBSCRIBE <level>
// all`) and shows the `0 OBC_CONSOLE <kind> <level> "<line>"` lines in the
// console's level colours, with a level filter, kind filters (commands,
// connections) and an input line that sends a command through this editor's
// 6999 connection (`send <command>` or the bare command) and shows the answer.
// For a renderer on this machine the renderer's own console window is meant
// (the dock says so but works as well).
#pragma once

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace obc {

class EngineBackend;

class RendererConsoleDock : public QWidget
{
    Q_OBJECT
public:
    explicit RendererConsoleDock(EngineBackend *backend, QWidget *parent = nullptr);

    // The dock is visible: subscribe (or not).
    void setActive(bool on);
    // Lines shown so far (tests).
    int lineCount() const;
    QString text() const;
    // The manual's picture (--doc-shots): an empty view, then these commands sent as if typed.
    void showForPicture(const QStringList &commands);

public slots:
    void appendLine(const QString &kind, const QString &level, const QString &text);

private:
    void sendInput();
    void sendLine(QString line);
    void updateNote();

    QPointer<EngineBackend> m_backend;
    QPlainTextEdit *m_view = nullptr;
    QComboBox *m_level = nullptr;
    QCheckBox *m_commands = nullptr, *m_connections = nullptr;
    QLineEdit *m_input = nullptr;
    QLabel *m_note = nullptr;
    bool m_active = false;
    int m_lines = 0;
    QStringList m_history;
    int m_historyPos = 0;
};

} // namespace obc
