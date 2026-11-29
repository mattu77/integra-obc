// The renderer console's core (specs/native/split/console.md SC§3, §5.3, §6,
// §7): records produced wait-free from any thread into per-thread rings, one
// console thread that drains them every 5 ms, formats the lines of SC§1.3
// (`[YYYY-MM-DD HH:MM:SS.mmm] [L]: message`), appends them to the scroll-back
// store, writes the sinks (stderr / journal, the rotated log file, `log <file>`
// copies), keeps the command trace ring (the last 500 commands), writes
// snapshots (`clog`) and the crash log. No Qt GUI here: the window (ConsoleWindow)
// only reads the store.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

namespace obc::console {

// SC§3: the one-letter level of the prefix; Command is the `C` of command lines.
enum class Level : quint8 { Trace, Debug, Info, Warning, Error, Critical, Command };
// SC§3: the kinds of lines (the file sink's category).
enum class Kind : quint8 { System, Connection, Command, Internal, Broadcast, Error, Scene, Hub, OnAir, Script, Resource, Stats, Console };
// SC§2.2: the channel filter.
enum class Channel : quint8 { System, Gui, Binary, External, View, Script, Console };

char levelLetter(Level level);
const char *levelName(Level level);      // "info" …
const char *kindName(Kind kind);         // "system" …
const char *channelName(Channel ch);     // "system", "6999", "6998", "6100", "view", "script", "console"
// The prefix of a command line in the original's form (SC§1.4): `GUI` for both
// GUI ports, `6100`, `script`, `console`, `view`, `int` for internal commands.
const char *channelPrefix(Channel ch, Kind kind);

// One line as the store keeps it (formatted text after the `[time] [L]: ` prefix).
struct Line {
    qint64 timeMs = 0;
    Level level = Level::Info;
    Kind kind = Kind::System;
    Channel channel = Channel::System;
    quint32 client = 0;
    quint8 colour = 0;     // script Println colour index (SC§2.3); 0 = none
    bool continuation = false; // the second line of a two-line message (error cause, indented reply)
    QString text;
    // SC§3 truncation: a multi-line reply shows its first line plus a count; `detail` keeps
    // the whole reply (as traced, ≤ maxLineBytes) for the window's expansion (SC§5.3).
    QString detail;
    bool expanded = false;     // the window shows `detail` under the line (window copy only)
};

// `[YYYY-MM-DD HH:MM:SS.mmm] [L]: ` for a time stamp (local time, SC§1.3).
QString prefix(qint64 timeMs, Level level);
// The level a line shows: with `console.commandFormat = original` (the default)
// command lines carry the original's `[I]` (SC§1.4: every command line is at
// level I); with `extended` they show `[C]` (SC§3). Filters keep Level::Command.
Level displayLevel(Level level);
void setOriginalCommandFormat(bool on); // Log::start() sets it from Options
QString formatLine(const Line &line);   // prefix (with displayLevel) + text
// Truncation of command text (SC§3): over `maxBytes` UTF-8 bytes → cut + ` …(+<n> B)`.
QString truncated(const QString &text, int maxBytes);

// --- producers (any thread, wait-free after the first call of a thread) ---------------------
void log(Kind kind, Level level, const QString &text, Channel channel = Channel::System, quint32 client = 0, quint8 colour = 0);
// Convenience wrappers.
inline void info(Kind kind, const QString &text, Channel ch = Channel::System, quint32 client = 0) { log(kind, Level::Info, text, ch, client); }
inline void warning(Kind kind, const QString &text, Channel ch = Channel::System, quint32 client = 0) { log(kind, Level::Warning, text, ch, client); }
inline void error(Kind kind, const QString &text, Channel ch = Channel::System, quint32 client = 0) { log(kind, Level::Error, text, ch, client); }

// Command tracing (SC§3 kinds command / broadcast / error, SC§5.3 trace ring).
struct CommandEvent {
    Channel channel = Channel::Gui;
    quint32 client = 0;
    QString id;            // the request id as received ("-1" for posted commands)
    bool silent = false;   // posted (-1): no reply line
    QString request;
    QString reply;         // the payload (an error in the ERROR <…> form)
    bool error = false;
    qint64 durationUs = 0;
    qint64 frame = -1;     // the frame at which it took effect (OT§5), -1 unknown
    bool internal = false; // not from a socket (script, plugin, console)
    QString origin;        // internal: "script #c", "console", …
};
// The cheap gate of SC§6 rule 3: one relaxed atomic load.
bool commandsWanted();
void traceCommand(const CommandEvent &event);                     // request + reply lines (when wanted) + the trace ring (always)
void traceBroadcast(Channel channel, const QString &payload, int recipients);
// SC§3 `error` kind, always logged: the two lines of the original.
void commandFailed(Channel channel, quint32 client, const QString &command, const QString &reason);

// --- the console thread and its state (control: main thread) ------------------------------
struct Options {
    QString logFile;          // SC§7 log file ("" = none); rotated 10 x 10 MB
    Level fileLevel = Level::Info;
    bool fileCommands = false; // communication.log = all
    Level streamLevel = Level::Info;
    bool streamCommands = false; // command lines on stderr while Show Commands is on
    int scrollbackLines = 100000;
    qint64 scrollbackBytes = qint64(64) << 20;
    int maxLineBytes = 4096;
    int traceSize = 500;
    bool showCommands = false;    // console.showCommands
    bool showInternal = false;
    bool showBroadcasts = false;
    bool originalCommandFormat = true; // console.commandFormat = original
    QString instanceName;         // "1" (crash log and clog names)
    QString stateDir;             // $XDG_STATE_HOME/obc
};

class Log : public QObject
{
    Q_OBJECT
public:
    static Log &instance();
    static QString defaultStateDir(); // $XDG_STATE_HOME/obc

    // Starts the console thread with these options (once); installs the Qt
    // message handler (every qCInfo … becomes a `system` line).
    void start(const Options &options);
    // Drains the rings, flushes the sinks and stops the thread (idempotent).
    void stop();
    bool running() const { return m_running.load(); }
    const Options &options() const { return m_options; }

    // Show Commands (SC§4): command lines are formatted and shown / written.
    void setShowCommands(bool on);
    bool showCommands() const;
    void setShowInternal(bool on);
    void setShowBroadcasts(bool on);
    bool showInternal() const;
    bool showBroadcasts() const;

    // The scroll-back store (console thread writes, any thread reads under the lock).
    int lineCount() const;
    quint64 firstLineIndex() const; // the index of the oldest kept line (lines are numbered from 0)
    QList<Line> lines(quint64 from, int count) const; // by absolute index
    quint64 revision() const;      // incremented on every change (the window polls at ≤ 30 Hz)
    void clear();                  // `clear`: the window's scroll-back only (files keep everything)
    quint64 clearCount() const;    // how many times clear() ran (the window resets its copy)

    // Sinks (SC§5.1, SC§7).
    bool setCopyFile(const QString &path, QString *error = nullptr); // `log <file>`; "" = off
    QString copyFile() const;
    void flushFiles();

    // Snapshots (SC§5.3). `header` is the app's state block, set when it changes.
    void setBanner(const QStringList &lines);
    void setStateHeader(const QStringList &lines);
    // SC§5.3: "the last frame timings (program and views)" for snapshots; called by
    // snapshotText() on the thread that writes the snapshot (never by the crash handler).
    void setTimingsProvider(std::function<QStringList()> provider);
    QString writeSnapshot(const QString &path = {}); // `clog [<path>]`; returns the file written ("" on failure)
    QString snapshotText() const;
    // The crash handler (SL§6.1): async-signal-safe writing of pre-formatted buffers.
    void installCrashHandler();

    // Statistics (tests, SA20): records dropped because a ring was full.
    quint64 dropped() const;
    quint64 produced() const;

signals:
    // From the console thread, at most every 33 ms while lines arrive.
    void linesChanged();
    // An error line arrived (console.showOnError).
    void errorLogged();

private:
    friend void log(Kind, Level, const QString &, Channel, quint32, quint8);
    friend void traceCommand(const CommandEvent &);
    friend void traceBroadcast(Channel, const QString &, int);
    friend bool commandsWanted();
    struct Impl;
    Log();
    ~Log() override;
    std::unique_ptr<Impl> d;
    Options m_options;
    std::atomic<bool> m_running{false};
};

} // namespace obc::console
