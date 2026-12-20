// The renderer console window (specs/native/split/console.md SC§2, §4, §5):
// a Qt Widgets window drawn as a terminal — the filter bar (F2), a text grid
// of 8 × 16 px cells (120 × 40 at start, reflowing to the window width), the
// scroll-back with auto-follow and the "▼ n new lines (End)" marker, mouse
// selection and copy, Ctrl+F search, the input line with the prompt `# `,
// history and the completion columns of SC§5.2. Colours come from one theme
// table (Theme.h). The window only paints from the log's store on the GUI
// thread; producers never wait for it (SC§6 rule 5).
#pragma once

#include "Console.h"
#include "ConsoleCommands.h"
#include "Theme.h"

#include <QFont>
#include <QWidget>

#include <memory>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QScrollBar;
class QToolButton;

namespace obc::console {

struct WindowSettings {
    int instance = 1;
    QString title;              // console.title ("" = "OBC Renderer [<instance>]")
    QString theme = QStringLiteral("dark");
    QColor textBackground;      // console.textBackground (theme original)
    QString font;               // console.font ("" = system monospace, 8 x 16 cells)
    bool onTop = false;         // console.onTop
    bool showOnError = false;   // console.showOnError
    bool showReplies = true;
    int columns = 120;          // SC§2.2 initial grid
    int rows = 40;
    QString historyFile;        // $XDG_STATE_HOME/obc/console-history-<n>
};

class ConsoleView;
class ConsoleInput;

class ConsoleWindow : public QWidget
{
    Q_OBJECT
public:
    ConsoleWindow(const WindowSettings &settings, Hooks hooks, QWidget *parent = nullptr);
    ~ConsoleWindow() override;

    // ` — EDIT` / ` — ON AIR` in the title (SC§2.2).
    void setMode(const QString &mode);
    // MAIN SHOW_COMMANDS <on> (SC§2.1): on = command lines on, shown, raised,
    // kept above; off = command lines off, minimised.
    void showCommands(bool on);
    // The filter toggles (also from the console's `show …` commands).
    void setShowInternal(bool on);
    void setShowBroadcasts(bool on);
    void setShowReplies(bool on);
    void setLevelThreshold(Level level);
    const Theme &theme() const { return m_theme; }
    Commands &commands() { return *m_commands; }
    ConsoleView *view() const { return m_view; }
    QWidget *inputLine() const; // the input line (the manual's pictures type into it)
    QWidget *filterBar() const { return m_filterBar; }

    // Tests: the visible text rows as the view paints them.
    QStringList visibleRows() const;

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void buildFilterBar();
    void applyFilters();
    void updateTitle();

    WindowSettings m_settings;
    Theme m_theme;
    QFont m_font;
    std::unique_ptr<Commands> m_commands;
    QWidget *m_filterBar = nullptr;
    QToolButton *m_toggleCommands = nullptr;
    QToolButton *m_toggleInternal = nullptr;
    QToolButton *m_toggleBroadcasts = nullptr;
    QToolButton *m_toggleReplies = nullptr;
    QComboBox *m_level = nullptr;
    QComboBox *m_channel = nullptr;
    QComboBox *m_client = nullptr;
    QLineEdit *m_find = nullptr;
    ConsoleView *m_view = nullptr;
    ConsoleInput *m_input = nullptr;
    QString m_mode = QStringLiteral("EDIT");
    bool m_commandsOn = false;
};

// The text grid.
class ConsoleView : public QWidget
{
    Q_OBJECT
public:
    struct Filter {
        bool commands = false, internal = false, broadcasts = false, replies = true;
        Level level = Level::Info;
        int channel = -1;   // -1 all, else Channel
        quint32 client = 0; // 0 all
        QString find;
    };
    ConsoleView(const Theme &theme, const QFont &font, int cellW, int cellH, QWidget *parent);
    void setFilter(const Filter &f);
    const Filter &filter() const { return m_filter; }
    void setTheme(const Theme &t) { m_theme = t; update(); }
    QSize cellSize() const { return {m_cellW, m_cellH}; }
    QSize sizeHint() const override { return {m_cellW * 120 + 16, m_cellH * 40}; }
    void scrollToEnd();
    void findNext();
    QString selectedText() const;
    void copySelection();
    QStringList rowsText() const; // what is painted now (tests)
    // SC§3 / §5.3: shows or hides the full reply under a truncated reply line (Enter on the
    // selection, double click). Returns how many lines changed.
    int toggleExpanded();
    int expandLastReply(); // tests: the newest line with a detail
    QScrollBar *scrollBar() const { return m_bar; }

signals:
    void clientTagClicked(quint32 client);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    struct Row {
        quint64 index = 0; // the filtered line (position in m_lines)
        int segment = 0;   // the wrapped row of that line
        QString text;      // the row's text (prefix included in segment 0)
        int prefixCells = 0;
        Line line;         // a copy: the filtered vector may move while rows are kept
    };
    bool passes(const Line &l) const;
    void refresh();                 // pull new lines from the store, apply the filter
    void rebuild();                 // the filter changed: refilter everything kept
    std::vector<Row> layout() const; // the rows to paint (bottom-aligned in follow mode)
    int columns() const;
    int rows() const;
    void updateBar();
    QColor textColour(const Line &l) const;
    void drawRow(QPainter &p, const Row &r, int y, bool selected) const;

    Theme m_theme;
    QFont m_font;
    int m_cellW = 8, m_cellH = 16;
    Filter m_filter;
    std::vector<Line> m_lines;        // the filtered lines (a copy; the store may drop the oldest)
    quint64 m_seen = 0;               // absolute store index already pulled
    quint64 m_revision = 0;
    quint64 m_clears = 0;
    bool m_follow = true;
    qint64 m_top = 0;                 // first visible filtered line when not following
    quint64 m_newSinceScroll = 0;
    QScrollBar *m_bar = nullptr;
    qint64 m_selStart = -1, m_selEnd = -1; // filtered line indices (inclusive)
    bool m_selecting = false;
    QTimer *m_refreshTimer = nullptr;
    mutable std::vector<Row> m_painted;
};

// The input line with the completion columns.
class ConsoleInput : public QWidget
{
    Q_OBJECT
public:
    ConsoleInput(const Theme &theme, const QFont &font, int cellW, int cellH, const QString &historyFile, QWidget *parent);
    ~ConsoleInput() override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }
    QString text() const { return m_text; }
    void setTheme(const Theme &t) { m_theme = t; update(); }

signals:
    void submitted(const QString &line);

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override { setFocus(); }
    void focusInEvent(QFocusEvent *) override { update(); }
    void focusOutEvent(QFocusEvent *) override { update(); }
    bool focusNextPrevChild(bool) override { return false; } // Tab completes, it does not move focus

private:
    void openCompletion();
    void closeCompletion();
    void acceptCompletion();
    void moveSelection(int delta);
    int completionRows() const;
    void loadHistory();
    void saveHistory();

    Theme m_theme;
    QFont m_font;
    int m_cellW = 8, m_cellH = 16;
    QString m_text;
    int m_cursor = 0;
    QStringList m_history;
    int m_historyPos = -1;
    QString m_historyDraft;
    QString m_historyFile;
    QList<Commands::Candidate> m_candidates;
    int m_selected = -1;
    int m_wordStart = 0, m_wordEnd = 0;
    QString m_lineBeforeCompletion;
};

} // namespace obc::console
