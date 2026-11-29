// VizScript editing against the engine (specs/protocol/editor-commands-m6.md
// §8): source text, compile / check / stop, status, compile errors,
// functions, callbacks, tracepoints and their broadcasts. Edits stay local
// until apply(); the source is always sent in the quoted form (E§8.2).
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
}

namespace obc::script {

enum class State { Unknown, Editing, Running, Error };
State parseState(const QString &payload); // RUNNING / EDITING / RUN_TIME_ERROR
QString stateWord(State s);

// `COMPILESTATUS` -> `<line0> <col0> {<message>}` (E§8.3). The position in
// the message "(l/c)" is 1-based; the leading numbers are 0-based and stale
// after a later success: use them only when the message starts with "Error".
struct CompileStatus {
    bool ok = true;
    int line = 0;   // 1-based, 0 = unknown
    int column = 0; // 1-based
    QString message;
    bool valid = false;
};
CompileStatus parseCompileStatus(const QString &payload);

struct Function {
    QString name;
    int index = 0;
};
// `GETFUNCTIONS` -> `{{OnInit} 0} {{Bump} 1}`; `ct_error` after a failed compile.
QList<Function> parseFunctions(const QString &payload, bool *compileError = nullptr);

struct Callback {
    QString name;
    QString stub;   // "sub OnInit()"
    int index = 0;
    bool used = false;
};
QList<Callback> parseCallbacks(const QString &payload);

QList<int> parseTracepoints(const QString &payload); // "3 4 " -> {3, 4}

// `0 COMMAND SCRIPT VARIABLES #h <time> <line> {{<name> "<value>"} …}` (E§8.5).
struct TraceHit {
    QString owner; // "#53932"
    qint64 time = 0;
    int line = 0;
    QList<QPair<QString, QString>> variables;
    bool valid = false;
};
TraceHit parseTraceHit(const QString &commandText); // text after "COMMAND "

// SOURCE_CODE GET returns the source plus one '$' (E§8.2).
QString stripSource(const QString &payload);
// Line ends normalised to '\n', NULs dropped.
QString normalizeSource(const QString &text);

// Locations: `owner` is "#S" (scene script) or "#c" (container script).
QString plugin(const QString &owner);   // #o*SCRIPT*PLUGIN
QString instance(const QString &owner); // #o*SCRIPT*INSTANCE
QString sourceGet(const QString &owner);
QString sourceSet(const QString &owner, const QString &text); // …SOURCE_CODE SET "<text>"
QString compile(const QString &owner);       // compile and run
QString compileOnly(const QString &owner);   // COMPILESCRIPT 0 (check, stays EDITING)
QString stop(const QString &owner);
QString status(const QString &owner);
QString compileStatus(const QString &owner);
QString functions(const QString &owner);
QString callbacks(const QString &owner);
QString tracepoints(const QString &owner);
QString addTracepoint(const QString &owner, int line);
QString removeTracepoint(const QString &owner, int line);
QString clearTracepoints(const QString &owner);
QString nameGet(const QString &owner);
QString nameSet(const QString &owner, const QString &name);
QString keywords(const QString &owner);
QString symbols(const QString &owner);
// Container scripts (E§8.1): REMEMBER bracket mutations.
QString addScriptMutation(int container);    // #c*SCRIPT SET SCRIPT*SCRIPT
QString deleteScriptMutation(int container); // #c*SCRIPT DELETE
QString compileAll(const QString &scene);     // #S*CONTAINERSCRIPTS COMPILE_ALL
QString stopAll(const QString &scene);

// `KEYWORDS` -> `{{Do} {While} }{{For} {Next} }…` (no separator between groups).
QStringList parseKeywords(const QString &payload);
// `SYMBOLS` -> `{{Abs} F} {{Alpha} T} …`.
struct Symbol {
    QString name;
    QChar kind; // F function, T type, S specialised type, V value
};
QList<Symbol> parseSymbols(const QString &payload);

// Line where `sub|function <name>` starts (1-based; 0 = not found), case-insensitive.
int findProcedureLine(const QString &source, const QString &name);

class ScriptSession : public QObject
{
    Q_OBJECT
public:
    enum class Apply { CompileAndRun, Check, SetOnly };

    explicit ScriptSession(CommandBackend *link, QObject *parent = nullptr);

    // "#S" or "#c"; empty = none. Reloads.
    void setOwner(const QString &owner);
    QString owner() const { return m_owner; }
    void load();

    QString source() const { return m_source; }
    State state() const { return m_state; }
    const CompileStatus &lastCompile() const { return m_compile; }
    const QList<Function> &functionList() const { return m_functions; }
    const QList<Callback> &callbackList() const { return m_callbacks; }
    const QList<int> &tracepointList() const { return m_tracepoints; }
    QString scriptName() const { return m_name; }
    bool busy() const { return m_busy > 0; }

    // SOURCE_CODE SET "<text>" then COMPILE / COMPILESCRIPT 0 / nothing, then
    // COMPILESTATUS, STATUS, GETFUNCTIONS, GETCALLBACKS; tracepoints are
    // re-sent after the SET (UI §5.4).
    void apply(const QString &text, Apply mode);
    void stopScript();
    void toggleTracepoint(int line);
    void clearAllTracepoints();
    void rename(const QString &name);

    // Feeds an id-0 `COMMAND …` text.
    void handleEngineCommand(const QString &text);

signals:
    void loaded();
    void compiled(const obc::script::CompileStatus &status);
    void stateChanged(obc::script::State state);
    void functionsChanged();
    void tracepointsChanged();
    // Another client set the source of the shown script (E§11).
    void changedElsewhere();
    void traceHit(const obc::script::TraceHit &hit);
    void errorMessage(const QString &text);

private:
    void readMeta(std::function<void()> after = {});
    void begin() { ++m_busy; }
    void end();

    QPointer<CommandBackend> m_link;
    QString m_owner;
    QString m_source;
    QString m_name;
    State m_state = State::Unknown;
    CompileStatus m_compile;
    QList<Function> m_functions;
    QList<Callback> m_callbacks;
    QList<int> m_tracepoints;
    int m_ownSets = 0; // our SETs whose SCRIPT SET broadcast is still due
    int m_busy = 0;
    int m_gen = 0;
};

} // namespace obc::script

Q_DECLARE_METATYPE(obc::script::CompileStatus)
Q_DECLARE_METATYPE(obc::script::TraceHit)
