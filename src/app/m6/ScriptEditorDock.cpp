#include "ScriptEditorDock.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"
#include "help/HelpViewer.h"

#include "EngineController.h"
#include "Theme.h"
#include "Widgets.h"

#include <QAbstractItemView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QWheelEvent>
#include <QCheckBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStringListModel>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTime>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace obc {

using namespace script;

// --- highlighter ------------------------------------------------------------------

namespace {
const QStringList kBaseKeywords = {
    QStringLiteral("dim"),   QStringLiteral("as"),     QStringLiteral("sub"),    QStringLiteral("function"), QStringLiteral("end"),
    QStringLiteral("if"),    QStringLiteral("then"),   QStringLiteral("else"),   QStringLiteral("elseif"),   QStringLiteral("select"),
    QStringLiteral("case"),  QStringLiteral("is"),     QStringLiteral("to"),     QStringLiteral("do"),       QStringLiteral("loop"),
    QStringLiteral("while"), QStringLiteral("until"),  QStringLiteral("for"),    QStringLiteral("each"),     QStringLiteral("in"),
    QStringLiteral("next"),  QStringLiteral("step"),   QStringLiteral("exit"),   QStringLiteral("structure"), QStringLiteral("byval"),
    QStringLiteral("byref"), QStringLiteral("and"),    QStringLiteral("or"),     QStringLiteral("xor"),      QStringLiteral("not"),
    QStringLiteral("mod"),   QStringLiteral("cross"),  QStringLiteral("true"),   QStringLiteral("false"),    QStringLiteral("null")};
// `This` is a built-in object like Scene, Stage and System: coloured like them. (`Me` is not a
// word of the language, VL§1: it gets no colour.)
const QStringList kBaseTypes = {
    QStringLiteral("boolean"),  QStringLiteral("integer"),   QStringLiteral("double"),   QStringLiteral("string"),
    QStringLiteral("vertex"),   QStringLiteral("matrix"),    QStringLiteral("color"),    QStringLiteral("array"),
    QStringLiteral("variant"),  QStringLiteral("stringmap"), QStringLiteral("datetime"), QStringLiteral("uuid"),
    QStringLiteral("json"),     QStringLiteral("timecode"),  QStringLiteral("text"),     QStringLiteral("container"),
    QStringLiteral("scene"),    QStringLiteral("stage"),     QStringLiteral("director"), QStringLiteral("channel"),
    QStringLiteral("keyframe"), QStringLiteral("geometry"),  QStringLiteral("material"), QStringLiteral("image"),
    QStringLiteral("plugininstance"), QStringLiteral("sharedmemory"), QStringLiteral("system"), QStringLiteral("this")};
} // namespace

VizScriptHighlighter::VizScriptHighlighter(QTextDocument *doc)
    : QSyntaxHighlighter(doc)
{
    for (const QString &k : kBaseKeywords)
        m_keywords.insert(k);
    for (const QString &t : kBaseTypes)
        m_types.insert(t);
}

void VizScriptHighlighter::setVocabulary(const QStringList &keywords, const QList<Symbol> &symbols, const QStringList &callbacks)
{
    for (const QString &k : keywords)
        m_keywords.insert(k.toLower());
    for (const Symbol &s : symbols) {
        const QString n = s.name.section(u'[', 0, 0).toLower();
        if (s.kind == u'T' || s.kind == u'S')
            m_types.insert(n);
        else if (s.kind == u'F')
            m_functions.insert(n);
        else if (s.kind == u'V')
            m_constants.insert(n);
    }
    m_callbacks.clear();
    for (const QString &c : callbacks)
        m_callbacks.insert(c.toLower());
    rehighlight();
}

void VizScriptHighlighter::setUserFunctions(const QStringList &names)
{
    QSet<QString> u;
    for (const QString &n : names)
        u.insert(n.toLower());
    if (u == m_user)
        return;
    m_user = u;
    rehighlight();
}

void VizScriptHighlighter::highlightBlock(const QString &text)
{
    // Colours: keywords blue, types yellow-bold, user functions / numbers
    // orange, strings green, comments grey (ui §5.3; our values).
    QTextCharFormat kw, type, fn, num, str, comment, cb, constant;
    kw.setForeground(QColor(0x6c, 0xa8, 0xf0));
    type.setForeground(QColor(0xe8, 0xd0, 0x6a));
    type.setFontWeight(QFont::Bold);
    fn.setForeground(QColor(0xf0, 0xa0, 0x50));
    num.setForeground(QColor(0xf0, 0x90, 0x50));
    str.setForeground(QColor(0x8c, 0xc8, 0x6c));
    comment.setForeground(QColor(0x80, 0x84, 0x8a));
    comment.setFontItalic(true);
    cb.setFontUnderline(true);
    cb.setForeground(QColor(0xf0, 0xa0, 0x50));
    constant.setForeground(QColor(0xc0, 0x90, 0xe0));
    int i = 0;
    const int n = int(text.size());
    bool statementStart = true;
    while (i < n) {
        const QChar c = text[i];
        if (c == u'\'') {
            setFormat(i, n - i, comment);
            return;
        }
        if (c == u'"') {
            // To the closing quote or the end of the line; no escapes (E§8.3).
            int j = int(text.indexOf(u'"', i + 1));
            j = j < 0 ? n : j + 1;
            setFormat(i, j - i, str);
            i = j;
            statementStart = false;
            continue;
        }
        if (c.isDigit()) {
            int j = i;
            while (j < n && (text[j].isDigit() || text[j] == u'.' || text[j] == u'e' || text[j] == u'E'))
                ++j;
            setFormat(i, j - i, num);
            i = j;
            statementStart = false;
            continue;
        }
        if (c.isLetter() || c == u'_') {
            int j = i;
            while (j < n && (text[j].isLetterOrNumber() || text[j] == u'_'))
                ++j;
            const QString w = text.mid(i, j - i).toLower();
            if (statementStart && w == QLatin1String("rem")) {
                setFormat(i, n - i, comment);
                return;
            }
            if (m_keywords.contains(w))
                setFormat(i, j - i, kw);
            else if (m_types.contains(w))
                setFormat(i, j - i, type);
            else if (m_callbacks.contains(w))
                setFormat(i, j - i, cb);
            else if (m_user.contains(w) || m_functions.contains(w))
                setFormat(i, j - i, fn);
            else if (m_constants.contains(w))
                setFormat(i, j - i, constant);
            i = j;
            statementStart = false;
            continue;
        }
        if (c == u':')
            statementStart = true;
        ++i;
    }
}

// --- code editor -------------------------------------------------------------------

namespace {
class Gutter : public QWidget
{
public:
    explicit Gutter(ScriptCodeEdit *e)
        : QWidget(e)
        , m_edit(e)
    {
        setCursor(Qt::PointingHandCursor);
    }
    QSize sizeHint() const override { return {m_edit->gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent *e) override { m_edit->paintGutter(e); }
    void mousePressEvent(QMouseEvent *e) override
    {
        const QTextCursor c = m_edit->cursorForPosition(QPoint(0, int(e->position().y())));
        emit m_edit->gutterClicked(c.blockNumber() + 1);
    }

private:
    ScriptCodeEdit *m_edit;
};
} // namespace

ScriptCodeEdit::ScriptCodeEdit(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setObjectName(QStringLiteral("scriptEditor"));
    QFont f(QStringLiteral("monospace"));
    f.setStyleHint(QFont::Monospace);
    f.setPointSize(QSettings().value(QStringLiteral("scriptEditor/fontSize"), 10).toInt());
    setFont(f);
    setTabStopDistance(QFontMetricsF(f).horizontalAdvance(u' ') * 4);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    m_gutter = new Gutter(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(gutterWidth(), 0, 0, 0); });
    connect(this, &QPlainTextEdit::updateRequest, this, &ScriptCodeEdit::updateGutter);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &ScriptCodeEdit::highlightLines);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        if (m_errorLine) {
            m_errorLine = 0; // until the next edit (ui §5.4)
            highlightLines();
        }
    });
    setViewportMargins(gutterWidth(), 0, 0, 0);
    m_completer = new QCompleter(this);
    m_completer->setWidget(this);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    connect(m_completer, qOverload<const QString &>(&QCompleter::activated), this, [this](const QString &word) {
        QTextCursor c = textCursor();
        c.select(QTextCursor::WordUnderCursor);
        c.insertText(word);
        setTextCursor(c);
    });
    highlightLines();
}

int ScriptCodeEdit::gutterWidth() const
{
    int digits = 1;
    for (int m = qMax(1, blockCount()); m >= 10; m /= 10)
        ++digits;
    return 18 + fontMetrics().horizontalAdvance(u'9') * qMax(3, digits) + 6;
}

void ScriptCodeEdit::updateGutter(const QRect &rect, int dy)
{
    if (dy)
        m_gutter->scroll(0, dy);
    else
        m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
}

void ScriptCodeEdit::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    const QRect cr = contentsRect();
    m_gutter->setGeometry(QRect(cr.left(), cr.top(), gutterWidth(), cr.height()));
}

void ScriptCodeEdit::paintGutter(QPaintEvent *e)
{
    QPainter p(m_gutter);
    p.fillRect(e->rect(), theme::kPanel);
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    while (block.isValid() && top <= e->rect().bottom()) {
        if (block.isVisible() && bottom >= e->rect().top()) {
            const int line = block.blockNumber() + 1;
            if (m_tracepoints.contains(line)) {
                p.setRenderHint(QPainter::Antialiasing);
                p.setBrush(QColor(0xe0, 0x52, 0x4d));
                p.setPen(Qt::NoPen);
                const int d = qMin(10, fontMetrics().height() - 4);
                p.drawEllipse(QRect(4, top + (fontMetrics().height() - d) / 2, d, d));
            }
            p.setPen(line == m_errorLine ? QColor(0xff, 0x80, 0x80) : theme::kTextDim);
            p.drawText(0, top, m_gutter->width() - 4, fontMetrics().height(), Qt::AlignRight, QString::number(line));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
    }
}

void ScriptCodeEdit::setTracepoints(const QList<int> &lines)
{
    m_tracepoints = lines;
    m_gutter->update();
}

void ScriptCodeEdit::setErrorLine(int line)
{
    m_errorLine = line;
    highlightLines();
    m_gutter->update();
}

void ScriptCodeEdit::highlightLines()
{
    QList<QTextEdit::ExtraSelection> sel;
    QTextEdit::ExtraSelection cur;
    cur.format.setBackground(QColor(0x2a, 0x2e, 0x34));
    cur.format.setProperty(QTextFormat::FullWidthSelection, true);
    cur.cursor = textCursor();
    cur.cursor.clearSelection();
    sel << cur;
    if (m_errorLine > 0) {
        QTextBlock b = document()->findBlockByNumber(m_errorLine - 1);
        if (b.isValid()) {
            QTextEdit::ExtraSelection err;
            err.format.setBackground(QColor(0x5a, 0x24, 0x24));
            err.format.setProperty(QTextFormat::FullWidthSelection, true);
            err.cursor = QTextCursor(b);
            sel << err;
        }
    }
    setExtraSelections(sel);
}

void ScriptCodeEdit::goTo(int line, int column)
{
    QTextBlock b = document()->findBlockByNumber(qMax(0, line - 1));
    if (!b.isValid())
        return;
    QTextCursor c(b);
    c.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qBound(0, column - 1, int(b.length()) - 1));
    setTextCursor(c);
    centerCursor();
    setFocus();
}

void ScriptCodeEdit::commentSelection(bool comment)
{
    QTextCursor c = textCursor();
    const int start = document()->findBlock(c.selectionStart()).blockNumber();
    const int end = document()->findBlock(c.selectionEnd()).blockNumber();
    c.beginEditBlock();
    for (int i = start; i <= end; ++i) {
        QTextBlock b = document()->findBlockByNumber(i);
        QTextCursor bc(b);
        if (comment) {
            bc.insertText(QStringLiteral("'"));
        } else {
            const QString t = b.text();
            const int idx = int(t.indexOf(u'\''));
            if (idx >= 0 && t.left(idx).trimmed().isEmpty()) {
                bc.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, idx);
                bc.deleteChar();
            }
        }
    }
    c.endEditBlock();
}

void ScriptCodeEdit::setCompletionWords(const QStringList &words)
{
    QStringList w = words;
    w.removeDuplicates();
    w.sort(Qt::CaseInsensitive);
    m_completer->setModel(new QStringListModel(w, m_completer));
}

void ScriptCodeEdit::complete()
{
    QTextCursor c = textCursor();
    c.select(QTextCursor::WordUnderCursor);
    const QString prefix = c.selectedText();
    m_completer->setCompletionPrefix(prefix);
    if (m_completer->completionCount() == 0) {
        m_completer->popup()->hide();
        return;
    }
    QRect r = cursorRect();
    r.setWidth(240);
    m_completer->complete(r);
}

void ScriptCodeEdit::keyPressEvent(QKeyEvent *e)
{
    if (m_completer->popup()->isVisible()) {
        switch (e->key()) {
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Escape:
        case Qt::Key_Tab:
            e->ignore();
            return;
        default:
            break;
        }
    }
    if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_R) {
        emit compileRequested();
        return;
    }
    if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_Space) {
        complete();
        return;
    }
    if (e->key() == Qt::Key_F5) { // comment (shortcuts page; QUESTIONS M6-Q9)
        commentSelection(true);
        return;
    }
    if (e->key() == Qt::Key_F6) {
        commentSelection(false);
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
    if (m_autoComplete && !e->text().isEmpty() && e->text().front().isLetter()) {
        QTextCursor c = textCursor();
        c.select(QTextCursor::WordUnderCursor);
        if (c.selectedText().size() >= 2)
            complete();
        else
            m_completer->popup()->hide();
    }
}

void ScriptCodeEdit::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier) {
        QFont f = font();
        f.setPointSize(qBound(6, f.pointSize() + (e->angleDelta().y() > 0 ? 1 : -1), 32));
        setFont(f);
        setTabStopDistance(QFontMetricsF(f).horizontalAdvance(u' ') * 4);
        QSettings().setValue(QStringLiteral("scriptEditor/fontSize"), f.pointSize());
        setViewportMargins(gutterWidth(), 0, 0, 0);
        return;
    }
    QPlainTextEdit::wheelEvent(e);
}

// --- dock ----------------------------------------------------------------------------

ScriptEditorDock::ScriptEditorDock(ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    help::setHelpId(this, help::id::EditorScriptsEditor); // F1: the Script Editor section
    m_script = new ScriptSession(ctx.engine->link(), this);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // Tabs: Container Script | Scene Script (ui §5.1). The original's Shader tab and Add as
    // Plugin button are left out (OBC: removed, user decision 2026-11-20).
    m_tabs = new QTabBar(this);
    m_tabs->addTab(tr("Container Script"));
    m_tabs->addTab(tr("Scene Script"));
    m_tabs->setCurrentIndex(1);
    lay->addWidget(m_tabs);

    QWidget *head = ui::bar(QStringLiteral("dockToolbar"), this, 28);
    auto *hl = static_cast<QHBoxLayout *>(head->layout());
    m_run = ui::toolButton(head, QStringLiteral("play"), tr("Compile and Run (Ctrl+R)"));
    m_check = ui::toolButton(head, QStringLiteral("check"), tr("Check: compile without running"));
    m_find = ui::toolButton(head, QStringLiteral("search"), tr("Search and Replace"), true);
    m_revert = ui::toolButton(head, QStringLiteral("restore"), tr("Revert: reload the source from the Renderer"));
    for (QToolButton *b : {m_run, m_check, m_find, m_revert})
        hl->addWidget(b);
    hl->addWidget(ui::separator(head));
    m_target = new QLabel(head);
    m_target->setObjectName(QStringLiteral("dimLabel"));
    hl->addWidget(m_target);
    hl->addWidget(new QLabel(tr("Name"), head));
    m_name = new QLineEdit(head);
    m_name->setMaximumWidth(160);
    hl->addWidget(m_name);
    hl->addStretch(1);
    m_badge = new QLabel(head);
    m_badge->setContentsMargins(6, 0, 6, 0);
    hl->addWidget(m_badge);
    lay->addWidget(head);

    // "changed elsewhere" bar
    m_elsewhereBar = new QWidget(this);
    m_elsewhereBar->setStyleSheet(QStringLiteral("background: #4a3b1a;"));
    auto *el = new QHBoxLayout(m_elsewhereBar);
    el->setContentsMargins(6, 2, 6, 2);
    el->addWidget(new QLabel(tr("The script was changed elsewhere."), m_elsewhereBar), 1);
    auto *reload = new QToolButton(m_elsewhereBar);
    reload->setText(tr("Reload"));
    auto *keep = new QToolButton(m_elsewhereBar);
    keep->setText(tr("Keep mine"));
    el->addWidget(reload);
    el->addWidget(keep);
    m_elsewhereBar->hide();
    lay->addWidget(m_elsewhereBar);
    connect(reload, &QToolButton::clicked, this, [this] {
        m_elsewhereBar->hide();
        m_script->load();
    });
    connect(keep, &QToolButton::clicked, m_elsewhereBar, &QWidget::hide);

    auto *split = new QSplitter(Qt::Horizontal, this);
    auto *left = new QWidget(split);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(0);
    m_edit = new ScriptCodeEdit(left);
    m_edit->setAutoComplete(QSettings().value(QStringLiteral("scriptEditor/autocomplete"), true).toBool());
    m_hl = new VizScriptHighlighter(m_edit->document());
    ll->addWidget(m_edit, 1);

    // Find / Replace bar (ui §5.2 item 4)
    m_findBar = new QWidget(left);
    auto *fl = new QHBoxLayout(m_findBar);
    fl->setContentsMargins(4, 2, 4, 2);
    m_findText = new QLineEdit(m_findBar);
    m_findText->setPlaceholderText(tr("Find"));
    m_replaceText = new QLineEdit(m_findBar);
    m_replaceText->setPlaceholderText(tr("Replace with"));
    m_findCase = new QCheckBox(tr("Aa"), m_findBar);
    m_findWord = new QCheckBox(tr("ab"), m_findBar);
    m_findRegex = new QCheckBox(tr(".*"), m_findBar);
    auto *next = new QToolButton(m_findBar);
    next->setText(tr("Next"));
    auto *prev = new QToolButton(m_findBar);
    prev->setText(tr("Previous"));
    auto *rep = new QToolButton(m_findBar);
    rep->setText(tr("Replace"));
    auto *repAll = new QToolButton(m_findBar);
    repAll->setText(tr("Replace All"));
    for (QWidget *w : std::initializer_list<QWidget *>{m_findText, m_replaceText, m_findCase, m_findWord, m_findRegex, prev, next, rep, repAll})
        fl->addWidget(w);
    m_findBar->hide();
    ll->addWidget(m_findBar);
    auto doFind = [this](bool backward) {
        QTextDocument::FindFlags f;
        if (backward)
            f |= QTextDocument::FindBackward;
        if (m_findCase->isChecked())
            f |= QTextDocument::FindCaseSensitively;
        if (m_findWord->isChecked())
            f |= QTextDocument::FindWholeWords;
        bool found = m_findRegex->isChecked()
                         ? m_edit->find(QRegularExpression(m_findText->text(), m_findCase->isChecked()
                                                                                    ? QRegularExpression::NoPatternOption
                                                                                    : QRegularExpression::CaseInsensitiveOption),
                                        f)
                         : m_edit->find(m_findText->text(), f);
        if (!found) { // wrap around
            QTextCursor c = m_edit->textCursor();
            c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
            m_edit->setTextCursor(c);
            m_edit->find(m_findText->text(), f);
        }
    };
    connect(next, &QToolButton::clicked, this, [doFind] { doFind(false); });
    connect(prev, &QToolButton::clicked, this, [doFind] { doFind(true); });
    connect(m_findText, &QLineEdit::returnPressed, this, [doFind] { doFind(false); });
    connect(rep, &QToolButton::clicked, this, [this, doFind] {
        if (m_edit->textCursor().hasSelection())
            m_edit->textCursor().insertText(m_replaceText->text());
        doFind(false);
    });
    connect(repAll, &QToolButton::clicked, this, [this] {
        QString t = m_edit->toPlainText();
        if (m_findRegex->isChecked())
            t.replace(QRegularExpression(m_findText->text()), m_replaceText->text());
        else
            t.replace(m_findText->text(), m_replaceText->text(), m_findCase->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive);
        QTextCursor c(m_edit->document());
        c.select(QTextCursor::Document);
        c.insertText(t);
    });
    connect(m_find, &QToolButton::toggled, this, [this](bool on) {
        m_findBar->setVisible(on);
        if (on)
            m_findText->setFocus();
    });
    auto *f3 = new QShortcut(QKeySequence(Qt::Key_F3), m_edit, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(f3, &QShortcut::activated, this, [doFind] { doFind(false); });
    auto *f4 = new QShortcut(QKeySequence(Qt::Key_F4), m_edit, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(f4, &QShortcut::activated, this, [this, doFind] {
        QTextCursor c = m_edit->textCursor();
        c.select(QTextCursor::WordUnderCursor);
        m_findText->setText(c.selectedText());
        doFind(false);
    });

    m_status = new QLabel(left);
    m_status->setObjectName(QStringLiteral("scriptStatus"));
    m_status->setContentsMargins(6, 3, 6, 3);
    m_status->setCursor(Qt::PointingHandCursor);
    m_status->installEventFilter(this);
    ll->addWidget(m_status);

    // Side panel: Functions | Callbacks | Symbols | Debug | Help (ui §5.2 item 3).
    m_side = new QTabWidget(split);
    m_side->setTabPosition(QTabWidget::East);
    m_functions = new QListWidget(m_side);
    m_side->addTab(m_functions, tr("Functions"));
    m_callbacks = new QListWidget(m_side);
    m_side->addTab(m_callbacks, tr("Callbacks"));
    auto *symHost = new QWidget(m_side);
    auto *sl = new QVBoxLayout(symHost);
    sl->setContentsMargins(0, 0, 0, 0);
    m_symbolFilter = new QLineEdit(symHost);
    m_symbolFilter->setPlaceholderText(tr("Filter"));
    m_symbols = new QListWidget(symHost);
    sl->addWidget(m_symbolFilter);
    sl->addWidget(m_symbols, 1);
    m_side->addTab(symHost, tr("Symbols"));
    help::setHelpId(symHost, help::id::EditorScriptsLanguage); // F1: the language reference
    auto *dbgHost = new QWidget(m_side);
    auto *dl = new QVBoxLayout(dbgHost);
    dl->setContentsMargins(0, 0, 0, 0);
    m_debug = new QTreeWidget(dbgHost);
    m_debug->setHeaderLabels({tr("Name"), tr("Value")});
    dl->addWidget(m_debug, 1);
    auto *dbgButtons = new QHBoxLayout;
    auto *delTp = new QToolButton(dbgHost);
    delTp->setText(tr("Delete All Tracepoints"));
    auto *clrTr = new QToolButton(dbgHost);
    clrTr->setText(tr("Clear Traces"));
    dbgButtons->addWidget(delTp);
    dbgButtons->addWidget(clrTr);
    dl->addLayout(dbgButtons);
    m_side->addTab(dbgHost, tr("Debug"));
    // Help: the script language reference of the OBC manual (only when a manual is installed).
    QToolButton *helpWord = nullptr, *helpRef = nullptr;
    if (help::manualAvailable()) {
        auto *helpHost = new QWidget(m_side);
        auto *hpl = new QVBoxLayout(helpHost);
        helpWord = new QToolButton(helpHost);
        helpWord->setText(tr("Help for the word under the cursor"));
        helpWord->setToolTip(tr("Opens the script language reference of the manual and searches it for the word"));
        helpRef = new QToolButton(helpHost);
        helpRef->setText(tr("Open Script Reference"));
        helpRef->setToolTip(tr("Opens the script language reference of the manual"));
        hpl->addWidget(helpWord);
        hpl->addWidget(helpRef);
        hpl->addStretch(1);
        help::setHelpId(helpHost, help::id::EditorScriptsLanguage);
        m_side->addTab(helpHost, tr("Help"));
    }
    split->addWidget(left);
    split->addWidget(m_side);
    split->setStretchFactor(0, 4);
    split->setStretchFactor(1, 1);
    split->setSizes({640, 170});
    m_side->setMinimumWidth(120);
    lay->addWidget(split, 1);

    connect(delTp, &QToolButton::clicked, m_script, &ScriptSession::clearAllTracepoints);
    connect(clrTr, &QToolButton::clicked, m_debug, &QTreeWidget::clear);
    if (helpWord) {
        connect(helpWord, &QToolButton::clicked, this, [this] {
            QTextCursor c = m_edit->textCursor();
            c.select(QTextCursor::WordUnderCursor);
            openHelp(c.selectedText());
        });
        connect(helpRef, &QToolButton::clicked, this, [this] { openHelp(QString()); });
    }
    connect(m_symbolFilter, &QLineEdit::textChanged, this, [this](const QString &t) {
        for (int i = 0; i < m_symbols->count(); ++i)
            m_symbols->item(i)->setHidden(!m_symbols->item(i)->text().contains(t, Qt::CaseInsensitive));
    });
    connect(m_symbols, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        m_edit->textCursor().insertText(it->data(Qt::UserRole).toString());
        m_edit->setFocus();
    });
    connect(m_functions, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int line = findProcedureLine(m_edit->toPlainText(), it->text());
        if (line)
            m_edit->goTo(line);
    });
    connect(m_callbacks, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const QString name = it->data(Qt::UserRole).toString();
        const int line = findProcedureLine(m_edit->toPlainText(), name);
        if (line) {
            m_edit->goTo(line);
            return;
        }
        // Not implemented: insert its stub at the end (ui §5.2).
        QTextCursor c(m_edit->document());
        c.movePosition(QTextCursor::End);
        QString prefix = m_edit->toPlainText().endsWith(u'\n') || m_edit->toPlainText().isEmpty() ? QString() : QStringLiteral("\n");
        c.insertText(prefix + it->data(Qt::UserRole + 1).toString() + QStringLiteral("\n\nend sub\n"));
        m_edit->goTo(m_edit->document()->blockCount() - 2);
    });

    connect(m_tabs, &QTabBar::tabBarClicked, this, [this](int i) {
        if (i == m_tabs->currentIndex())
            return;
        if (!confirmLeave()) {
            QTimer::singleShot(0, this, [this, i] {
                QSignalBlocker b(m_tabs);
                m_tabs->setCurrentIndex(i == 0 ? 1 : 0);
            });
            return;
        }
        QTimer::singleShot(0, this, [this, i] { setOwner(i == 0 ? m_containerOwner : m_scene); });
    });
    connect(m_run, &QToolButton::clicked, this, [this] {
        if (m_script->state() == State::Running && !hasLocalEdits())
            stop();
        else
            compileAndRun();
    });
    connect(m_check, &QToolButton::clicked, this, &ScriptEditorDock::check);
    connect(m_revert, &QToolButton::clicked, this, [this] {
        if (!hasLocalEdits() || QMessageBox::question(this, tr("Revert Script"), tr("Discard your unsent edits?")) == QMessageBox::Yes)
            m_script->load();
    });
    connect(m_edit, &ScriptCodeEdit::compileRequested, this, &ScriptEditorDock::compileAndRun);
    connect(m_edit, &ScriptCodeEdit::gutterClicked, m_script, &ScriptSession::toggleTracepoint);
    connect(m_edit, &QPlainTextEdit::textChanged, this, &ScriptEditorDock::updateState);
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (!m_name->text().trimmed().isEmpty() && m_name->text() != m_script->scriptName())
            m_script->rename(m_name->text());
    });
    connect(m_script, &ScriptSession::loaded, this, &ScriptEditorDock::loadFromSession);
    connect(m_script, &ScriptSession::compiled, this, [this](const CompileStatus &s) {
        m_loadedSource = m_script->source();
        showCompile(s);
        updateSidePanel();
        updateState();
        emit compiled(m_script->owner());
    });
    connect(m_script, &ScriptSession::stateChanged, this, &ScriptEditorDock::updateState);
    connect(m_script, &ScriptSession::functionsChanged, this, &ScriptEditorDock::updateSidePanel);
    connect(m_script, &ScriptSession::tracepointsChanged, this, [this] { m_edit->setTracepoints(m_script->tracepointList()); });
    connect(m_script, &ScriptSession::changedElsewhere, this, [this] {
        if (!hasLocalEdits())
            m_script->load();
        else
            m_elsewhereBar->show();
    });
    connect(m_script, &ScriptSession::traceHit, this, [this](const TraceHit &h) {
        auto *top = new QTreeWidgetItem(m_debug, {tr("Line %1 @ %2").arg(h.line).arg(QTime::currentTime().toString(QStringLiteral("hh:mm:ss")))});
        for (const auto &[name, value] : h.variables)
            new QTreeWidgetItem(top, {name, value});
        top->setExpanded(true);
        m_side->setCurrentIndex(3);
    });
    connect(m_script, &ScriptSession::errorMessage, this, &ScriptEditorDock::statusMessage);
    updateState();
}

void ScriptEditorDock::openHelp(const QString &word)
{
    // The OBC manual's script language reference; a word is then searched in the manual.
    if (!help::open(QString::fromLatin1(help::id::EditorScriptsLanguage))) {
        emit statusMessage(tr("The OBC manual is not installed."));
        return;
    }
    const QString w = word.trimmed();
    if (!w.isEmpty() && help::viewer())
        help::viewer()->search(w);
}

bool ScriptEditorDock::hasLocalEdits() const
{
    return !m_script->owner().isEmpty() && script::normalizeSource(m_edit->toPlainText()) != script::normalizeSource(m_loadedSource);
}

bool ScriptEditorDock::confirmLeave()
{
    if (!hasLocalEdits())
        return true;
    QMessageBox box(QMessageBox::Question, tr("Apply script changes?"),
                    tr("The script has changes that were not sent to the Renderer."), QMessageBox::NoButton, this);
    auto *apply = box.addButton(tr("Apply"), QMessageBox::AcceptRole);
    auto *discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(apply);
    box.exec();
    if (box.clickedButton() == apply) {
        m_script->apply(m_edit->toPlainText(), ScriptSession::Apply::SetOnly);
        m_loadedSource = m_edit->toPlainText();
        return true;
    }
    if (box.clickedButton() == discard) {
        m_loadedSource = m_edit->toPlainText(); // treat as clean
        return true;
    }
    return false;
}

void ScriptEditorDock::showContainerScript(int container, const QString &containerName)
{
    const QString owner = QStringLiteral("#%1").arg(container);
    if (m_script->owner() == owner && m_tabs->currentIndex() == 0) {
        emit raiseRequested();
        return;
    }
    if (!confirmLeave())
        return;
    m_containerOwner = owner;
    m_containerName = containerName;
    {
        QSignalBlocker b(m_tabs);
        m_tabs->setCurrentIndex(0);
    }
    setOwner(owner);
    emit raiseRequested();
}

void ScriptEditorDock::setScene(const QString &scene)
{
    if (scene == m_scene)
        return;
    // A scene switch drops unsent edits after asking (ui §5.4); Cancel is not
    // possible here (the scene is already switched): Apply or Discard only.
    if (hasLocalEdits() && !m_scene.isEmpty())
        m_script->apply(m_edit->toPlainText(), ScriptSession::Apply::SetOnly);
    m_scene = scene;
    m_containerOwner.clear();
    m_containerName.clear();
    {
        QSignalBlocker b(m_tabs);
        m_tabs->setCurrentIndex(1);
    }
    setOwner(scene);
}

void ScriptEditorDock::showSceneScript()
{
    if (!confirmLeave())
        return;
    {
        QSignalBlocker b(m_tabs);
        m_tabs->setCurrentIndex(1);
    }
    setOwner(m_scene);
    emit raiseRequested();
}

void ScriptEditorDock::setOwner(const QString &owner)
{
    m_elsewhereBar->hide();
    m_target->setText(owner.isEmpty() ? tr("(no script)")
                      : owner == m_scene ? tr("Scene script")
                                         : tr("Container %1").arg(m_containerName.isEmpty() ? owner : m_containerName));
    m_loadedSource.clear();
    {
        QSignalBlocker b(m_edit);
        m_edit->setPlainText(QString());
    }
    m_edit->setErrorLine(0);
    m_script->setOwner(owner);
    if (!owner.isEmpty())
        loadVocabulary();
    updateState();
}

void ScriptEditorDock::loadVocabulary()
{
    // KEYWORDS and SYMBOLS once per session (ui §5.4) [R].
    if (m_vocabularyLoaded || m_script->owner().isEmpty())
        return;
    m_vocabularyLoaded = true;
    CommandBackend *link = m_ctx.engine->link();
    const QString o = m_script->owner();
    link->send(script::keywords(o), this, [this](const EngineReply &r) {
        if (r.ok())
            m_keywords = parseKeywords(r.payload);
    });
    link->send(script::symbols(o), this, [this](const EngineReply &r) {
        if (r.ok())
            m_symbolList = parseSymbols(r.payload);
        m_symbols->clear();
        for (const Symbol &s : std::as_const(m_symbolList)) {
            auto *it = new QListWidgetItem(QStringLiteral("[%1]  %2").arg(s.kind, s.name), m_symbols);
            it->setData(Qt::UserRole, s.name.section(u'[', 0, 0));
        }
        updateSidePanel();
    });
}

void ScriptEditorDock::loadFromSession()
{
    m_loadedSource = m_script->source();
    {
        QSignalBlocker b(m_edit);
        QString text = m_loadedSource;
        // A new container script starts with a template, local until compiled (ui §5.6).
        if (text.isEmpty() && m_script->owner() != m_scene && !m_script->owner().isEmpty())
            text = QStringLiteral("sub OnInit()\n\nend sub\n");
        m_edit->setPlainText(text);
    }
    m_name->setText(m_script->scriptName());
    m_edit->setTracepoints(m_script->tracepointList());
    m_edit->setErrorLine(0);
    m_status->clear();
    updateSidePanel();
    updateState();
}

void ScriptEditorDock::updateSidePanel()
{
    m_functions->clear();
    QStringList user;
    for (const Function &f : m_script->functionList()) {
        m_functions->addItem(f.name);
        user << f.name;
    }
    m_callbacks->clear();
    QStringList cbs;
    for (const Callback &c : m_script->callbackList()) {
        auto *it = new QListWidgetItem(c.name, m_callbacks);
        it->setData(Qt::UserRole, c.name);
        it->setData(Qt::UserRole + 1, c.stub);
        it->setToolTip(c.stub);
        if (c.used) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
        }
        cbs << c.name;
    }
    m_hl->setVocabulary(m_keywords, m_symbolList, cbs);
    m_hl->setUserFunctions(user);
    QStringList words = m_keywords;
    for (const Symbol &s : std::as_const(m_symbolList))
        words << s.name.section(u'[', 0, 0);
    words << cbs << user;
    m_edit->setCompletionWords(words);
}

void ScriptEditorDock::showCompile(const CompileStatus &s)
{
    if (!s.valid) {
        m_status->setText(tr("Compile status unknown"));
        m_status->setStyleSheet(QString());
        return;
    }
    if (s.ok) {
        m_status->setText(tr("Compile Status: OK"));
        m_status->setStyleSheet(QStringLiteral("color: #8cd86c;"));
        m_edit->setErrorLine(0);
    } else {
        m_status->setText(s.message);
        m_status->setStyleSheet(QStringLiteral("color: #ff7a7a;"));
        // Cursor to the reported 1-based line / column; highlight the line.
        if (s.line > 0) {
            m_edit->goTo(s.line, s.column);
            m_edit->setErrorLine(s.line);
        }
    }
}

void ScriptEditorDock::updateState()
{
    const bool has = !m_script->owner().isEmpty();
    const State st = m_script->state();
    const bool edits = hasLocalEdits();
    m_run->setEnabled(has);
    m_check->setEnabled(has);
    m_revert->setEnabled(has);
    m_name->setEnabled(has);
    m_edit->setReadOnly(!has);
    const bool showStop = st == State::Running && !edits;
    m_run->setIcon(theme::icon(showStop ? QStringLiteral("stop") : QStringLiteral("play")));
    m_run->setToolTip(showStop ? tr("Stop Script") : tr("Compile and Run (Ctrl+R)"));
    QString badge;
    QString css;
    switch (st) {
    case State::Running:
        badge = tr("running");
        css = QStringLiteral("color: #8cd86c;");
        break;
    case State::Editing:
        badge = tr("editing");
        css = QStringLiteral("color: #f0a030;");
        break;
    case State::Error:
        badge = tr("error");
        css = QStringLiteral("color: #ff7a7a;");
        break;
    case State::Unknown:
        break;
    }
    if (edits)
        badge += tr(" • unsent edits");
    m_badge->setText(badge);
    m_badge->setStyleSheet(css);
}

void ScriptEditorDock::compileAndRun()
{
    if (m_script->owner().isEmpty())
        return;
    m_status->setText(tr("Compiling…"));
    m_script->apply(m_edit->toPlainText(), ScriptSession::Apply::CompileAndRun);
}

void ScriptEditorDock::check()
{
    if (m_script->owner().isEmpty())
        return;
    m_status->setText(tr("Checking…"));
    m_script->apply(m_edit->toPlainText(), ScriptSession::Apply::Check);
}

void ScriptEditorDock::stop()
{
    m_script->stopScript();
}

bool ScriptEditorDock::eventFilter(QObject *o, QEvent *e)
{
    // Clicking the red status bar jumps to the error (ui §5.2 item 5).
    if (o == m_status && e->type() == QEvent::MouseButtonPress) {
        const CompileStatus &s = m_script->lastCompile();
        if (s.valid && !s.ok && s.line > 0)
            m_edit->goTo(s.line, s.column);
        return true;
    }
    return QWidget::eventFilter(o, e);
}

QString ScriptEditorDock::statusText() const
{
    return m_status->text();
}

} // namespace obc
