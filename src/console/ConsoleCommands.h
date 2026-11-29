// The console's input line (specs/native/split/console.md SC§5): the console
// commands (`?`/`help`, `send`, `log`, `clog`, `clear`, `flush`, `show`,
// `level`, `clients`, `stats`, `quit`) and the completion candidates of SC§5.2
// from OBC's own word tables (no Vizrt prose). Used by the window's input line
// and by `--console-stdin` in headless mode (SC§7); answers are printed as
// `console` lines of the log.
#pragma once

#include "Console.h"

#include <QList>
#include <QString>

#include <functional>

namespace obc::console {

struct Hooks {
    // Executes `command` as the console client (profile gui, owner rights); `done` may run on any thread.
    std::function<void(const QString &command, bool silent, std::function<void(const QString &answer, bool error)> done)> send;
    std::function<void(bool on)> showCommands;    // MAIN SHOW_COMMANDS semantics (window raise / minimise included)
    std::function<void(bool on)> showInternal;
    std::function<void(bool on)> showBroadcasts;
    std::function<void(bool on)> showReplies;
    std::function<void(Level)> setLevel;          // the window's level threshold
    std::function<QString()> stats;               // the latest statistics line
    std::function<bool()> onAir;                  // `quit` asks first when on air
    std::function<void()> quit;                   // clean shutdown
};

class Commands
{
public:
    explicit Commands(Hooks hooks);

    // One input line; prints the answer through the log (kind `console`).
    void execute(const QString &line);
    // `quit` on air asked "Quit? (y/N)": the next line answers it.
    bool awaitingConfirmation() const { return m_confirmQuit; }
    static QString helpText();

    struct Candidate {
        enum class Kind { Sub, Command, Enum, Help };
        QString word;
        Kind kind = Kind::Command;
    };
    // The candidates for the word under `cursor`; `wordStart`/`wordEnd` delimit
    // it in `line`. Sub-locations, commands and enum values of the typed
    // position, plus a help line (argument names and types) when known.
    static QList<Candidate> complete(const QString &line, int cursor, int *wordStart, int *wordEnd);
    // A word that matches a known name case-insensitively takes its case (SC§5.2).
    static QString caseCorrected(const QString &line);

private:
    void print(const QString &text, Level level = Level::Info);
    Hooks m_hooks;
    bool m_confirmQuit = false;
};

} // namespace obc::console
