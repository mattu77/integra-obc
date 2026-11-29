// VizScript editor (ui/editor-m6.md §5): Container Script / Scene Script tabs,
// a code editor with line numbers, tracepoint gutter and highlighting, the
// Functions / Callbacks / Symbols / Debug / Help side panel and compile
// status. The script's parameters are on the left column's pages (ui §5.5),
// not here. Engine traffic: ScriptSession
// (editor-commands-m6.md §8). Edits stay local until Compile and Run / Check.
#pragma once

#include "model/ScriptSession.h"
#include "props/EditorPages.h"

#include <QPlainTextEdit>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QTabBar;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QCompleter;
class QCheckBox;

namespace obc {

class VizScriptHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
public:
    explicit VizScriptHighlighter(QTextDocument *doc);
    void setVocabulary(const QStringList &keywords, const QList<script::Symbol> &symbols, const QStringList &callbacks);
    void setUserFunctions(const QStringList &names);

protected:
    void highlightBlock(const QString &text) override;

private:
    QSet<QString> m_keywords, m_types, m_functions, m_constants, m_callbacks, m_user;
};

class ScriptCodeEdit : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit ScriptCodeEdit(QWidget *parent = nullptr);
    int gutterWidth() const;
    void paintGutter(QPaintEvent *e);
    void setTracepoints(const QList<int> &lines);
    void setErrorLine(int line); // 0 clears
    void goTo(int line, int column = 1);
    void commentSelection(bool comment);
    void setCompletionWords(const QStringList &words);
    void setAutoComplete(bool on) { m_autoComplete = on; }

signals:
    void gutterClicked(int line);
    void compileRequested();

protected:
    void resizeEvent(QResizeEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void updateGutter(const QRect &rect, int dy);
    void highlightLines();
    void complete();

    QWidget *m_gutter = nullptr;
    QList<int> m_tracepoints;
    int m_errorLine = 0;
    QCompleter *m_completer = nullptr;
    bool m_autoComplete = true;
};

class ScriptEditorDock : public QWidget
{
    Q_OBJECT
public:
    ScriptEditorDock(ui::PanelContext ctx, QWidget *parent = nullptr);

    // Container Script tab target ("#c"), Scene Script tab target ("#S").
    void showContainerScript(int container, const QString &containerName);
    void setScene(const QString &scene);
    void showSceneScript();
    // Asks "Apply script changes?" when there are unsent edits. false = Cancel.
    bool confirmLeave();

    // In-process automation (self-test).
    script::ScriptSession *session() const { return m_script; }
    ScriptCodeEdit *editor() const { return m_edit; }
    void compileAndRun();
    void check();
    void stop();
    QString statusText() const;
    bool hasLocalEdits() const;

signals:
    void statusMessage(const QString &text);
    void raiseRequested();
    // `owner` ("#S" / "#c") compiled: its registered parameters may have changed.
    void compiled(const QString &owner);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void setOwner(const QString &owner);
    void loadFromSession();
    void updateState();
    void updateSidePanel();
    void showCompile(const script::CompileStatus &s);
    void loadVocabulary();
    void openHelp(const QString &word);

    ui::PanelContext m_ctx;
    script::ScriptSession *m_script = nullptr;
    QString m_scene;
    QString m_containerOwner; // "#c" of the Container Script tab
    QString m_containerName;
    QTabBar *m_tabs = nullptr;
    QLabel *m_target = nullptr;
    QLineEdit *m_name = nullptr;
    QToolButton *m_run = nullptr;
    QToolButton *m_check = nullptr;
    QToolButton *m_find = nullptr;
    QToolButton *m_revert = nullptr;
    QLabel *m_badge = nullptr;
    ScriptCodeEdit *m_edit = nullptr;
    VizScriptHighlighter *m_hl = nullptr;
    QWidget *m_findBar = nullptr;
    QLineEdit *m_findText = nullptr;
    QLineEdit *m_replaceText = nullptr;
    QCheckBox *m_findCase = nullptr;
    QCheckBox *m_findWord = nullptr;
    QCheckBox *m_findRegex = nullptr;
    QWidget *m_elsewhereBar = nullptr;
    QTabWidget *m_side = nullptr;
    QListWidget *m_functions = nullptr;
    QListWidget *m_callbacks = nullptr;
    QListWidget *m_symbols = nullptr;
    QLineEdit *m_symbolFilter = nullptr;
    QTreeWidget *m_debug = nullptr;
    QLabel *m_status = nullptr;
    QString m_loadedSource; // what the engine has (local edits = differ)
    bool m_vocabularyLoaded = false;
    QStringList m_keywords;
    QList<script::Symbol> m_symbolList;
};

} // namespace obc
