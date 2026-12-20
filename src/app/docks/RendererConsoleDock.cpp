#include "RendererConsoleDock.h"

#include "EngineBackend.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVBoxLayout>

namespace obc {

namespace {

// The levels in filter order (SC§3, the console's `level` names).
const QStringList &levels()
{
    static const QStringList l{QStringLiteral("trace"), QStringLiteral("debug"), QStringLiteral("info"), QStringLiteral("warning"),
                               QStringLiteral("error"), QStringLiteral("critical")};
    return l;
}

// The console's dark-theme level colours (SC§2.3): errors red, warnings yellow, commands cyan,
// debug / trace grey, info light grey.
QColor colourFor(const QString &level)
{
    if (level == QLatin1String("error") || level == QLatin1String("critical"))
        return QColor(255, 85, 85);
    if (level == QLatin1String("warning"))
        return QColor(230, 200, 60);
    if (level == QLatin1String("command"))
        return QColor(90, 200, 220);
    if (level == QLatin1String("debug") || level == QLatin1String("trace"))
        return QColor(140, 140, 140);
    return QColor(210, 210, 210);
}

class HistoryFilter : public QObject
{
public:
    HistoryFilter(QStringList *history, int *pos, QObject *parent) : QObject(parent), m_history(history), m_pos(pos) {}
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::KeyPress)
            return false;
        auto *k = static_cast<QKeyEvent *>(e);
        auto *line = qobject_cast<QLineEdit *>(o);
        if (!line || (k->key() != Qt::Key_Up && k->key() != Qt::Key_Down) || m_history->isEmpty())
            return false;
        *m_pos = std::clamp(*m_pos + (k->key() == Qt::Key_Up ? -1 : 1), 0, int(m_history->size()));
        line->setText(*m_pos < m_history->size() ? m_history->at(*m_pos) : QString());
        return true;
    }

private:
    QStringList *m_history;
    int *m_pos;
};

} // namespace

RendererConsoleDock::RendererConsoleDock(EngineBackend *backend, QWidget *parent) : QWidget(parent), m_backend(backend)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(2, 2, 2, 2);
    auto *bar = new QHBoxLayout;
    bar->addWidget(new QLabel(tr("Level"), this));
    m_level = new QComboBox(this);
    for (const QString &l : levels())
        m_level->addItem(l);
    m_level->setCurrentText(QStringLiteral("info"));
    bar->addWidget(m_level);
    m_commands = new QCheckBox(tr("Commands"), this);
    m_commands->setChecked(true);
    m_commands->setToolTip(tr("Command lines (shown when the renderer's Show Commands is on)"));
    bar->addWidget(m_commands);
    m_connections = new QCheckBox(tr("Connections"), this);
    m_connections->setChecked(true);
    bar->addWidget(m_connections);
    m_note = new QLabel(this);
    m_note->setStyleSheet(QStringLiteral("color: palette(mid);"));
    bar->addWidget(m_note, 1);
    lay->addLayout(bar);
    m_view = new QPlainTextEdit(this);
    m_view->setReadOnly(true);
    m_view->setMaximumBlockCount(20000);
    m_view->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    QPalette p = m_view->palette();
    p.setColor(QPalette::Base, QColor(12, 12, 12));
    p.setColor(QPalette::Text, QColor(210, 210, 210));
    m_view->setPalette(p);
    lay->addWidget(m_view, 1);
    m_input = new QLineEdit(this);
    m_input->setPlaceholderText(tr("send <command>  (through this editor's connection)"));
    m_input->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_input->installEventFilter(new HistoryFilter(&m_history, &m_historyPos, this));
    lay->addWidget(m_input);
    connect(m_input, &QLineEdit::returnPressed, this, &RendererConsoleDock::sendInput);
    connect(m_level, &QComboBox::currentTextChanged, this, [this](const QString &level) {
        if (m_active && m_backend)
            m_backend->setConsoleMirror(true, level);
    });
    if (m_backend) {
        connect(m_backend, &EngineBackend::consoleLine, this, &RendererConsoleDock::appendLine);
        connect(m_backend, &EngineLink::handshakeFinished, this, [this] { updateNote(); });
    }
    updateNote();
}

void RendererConsoleDock::updateNote()
{
    if (!m_backend || !m_backend->isConnected())
        m_note->setText(tr("not connected"));
    else if (!m_backend->capabilities().hasToken(QStringLiteral("console-mirror")))
        m_note->setText(tr("this Renderer has no console mirror"));
    else if (m_backend->rendererIsRemote())
        m_note->setText(tr("remote renderer %1").arg(m_backend->capabilities().tokenValue(QStringLiteral("host"))));
    else
        m_note->setText(tr("local renderer (its own console window shows the same)"));
}

void RendererConsoleDock::setActive(bool on)
{
    if (on == m_active)
        return;
    m_active = on;
    if (m_backend)
        m_backend->setConsoleMirror(on, m_level->currentText());
    updateNote();
}

int RendererConsoleDock::lineCount() const
{
    return m_lines;
}

QString RendererConsoleDock::text() const
{
    return m_view->toPlainText();
}

void RendererConsoleDock::appendLine(const QString &kind, const QString &level, const QString &text)
{
    if (kind == QLatin1String("command") && !m_commands->isChecked())
        return;
    if (kind == QLatin1String("connection") && !m_connections->isChecked())
        return;
    const int minLevel = levels().indexOf(m_level->currentText());
    const int lv = levels().indexOf(level);
    if (lv >= 0 && lv < minLevel)
        return;
    QScrollBar *sb = m_view->verticalScrollBar();
    const bool atEnd = sb->value() >= sb->maximum() - 2;
    QTextCharFormat f;
    f.setForeground(colourFor(level));
    QTextCursor c(m_view->document());
    c.movePosition(QTextCursor::End);
    if (!m_view->document()->isEmpty())
        c.insertBlock();
    c.insertText(text, f);
    ++m_lines;
    if (atEnd)
        sb->setValue(sb->maximum());
}

void RendererConsoleDock::sendInput()
{
    QString line = m_input->text().trimmed();
    if (line.isEmpty() || !m_backend)
        return;
    m_history.append(line);
    m_historyPos = int(m_history.size());
    m_input->clear();
    sendLine(line);
}

void RendererConsoleDock::showForPicture(const QStringList &commands)
{
    m_view->clear();
    m_lines = 0;
    for (const QString &c : commands)
        sendLine(c);
}

void RendererConsoleDock::sendLine(QString line)
{
    if (!m_backend)
        return;
    if (line.startsWith(QLatin1String("send "), Qt::CaseInsensitive))
        line = line.mid(5).trimmed();
    appendLine(QStringLiteral("console"), QStringLiteral("command"), QStringLiteral("# ") + line);
    QPointer<RendererConsoleDock> self(this);
    m_backend->consoleCommand(line, [self](const QString &answer, bool error) {
        if (self)
            self->appendLine(QStringLiteral("console"), error ? QStringLiteral("error") : QStringLiteral("command"),
                             answer.isEmpty() ? QStringLiteral("<empty>") : answer);
    });
}

} // namespace obc
