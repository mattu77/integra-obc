#include "ConsoleCommands.h"

#include <QStringList>

namespace obc::console {

namespace {

// --- OBC's word tables (SC§5.2): locations, their sub-locations and verbs ------------------------
struct LocationWords {
    const char *location;  // "MAIN", "MAIN*OBC_PUSH", "SCENE", … ("EDITOR*n" for numbered editors)
    const char *subs;      // space-separated sub-locations
    const char *verbs;     // space-separated commands
};

const LocationWords kLocations[] = {
    {"", "MAIN SCENE RENDERER EDITOR CONFIGURATION DATABASE CONSOLE GLOBAL MAIN_SCENE BACK_SCENE FRONT_SCENE TRIO", ""},
    {"MAIN", "OBC_CAPABILITIES OBC_SESSION OBC_PUSH OBC_CLIENTS GUI ONAIR STARTUP_MODE SYSTEM_GLOBALS HARDWARE BATCH DEBUG_CONTROL",
     "VERSION IS_ON_AIR IS_RENDERER_READY EXIT SHOW_COMMANDS SEND_ANSWER CLOG GET_MOCKED_PLUGINS ON_AIR SWITCH_EXTERNAL SWITCH_EDIT"},
    {"MAIN*OBC_CAPABILITIES", "", "GET"},
    {"MAIN*OBC_SESSION", "", "GET ADOPT"},
    {"MAIN*OBC_PUSH", "", "GET SET"},
    {"MAIN*OBC_CLIENTS", "", "GET"},
    {"MAIN*GUI", "PID", ""},
    {"MAIN*GUI*PID", "", "SET"},
    {"MAIN*ONAIR", "STATISTICS", "GET_ONAIR GET_INFO GET_PEER_INFO"},
    {"MAIN*ONAIR*STATISTICS", "", "GET"},
    {"MAIN*STARTUP_MODE", "", "GET"},
    {"MAIN*SYSTEM_GLOBALS", "OUTPUT_SIZE", ""},
    {"SCENE", "", "NEW LOAD SAVE SAVE_AS CLOSE RELOAD INFO IS_CHANGED MARK_UNCHANGED"},
    {"RENDERER", "BACK_LAYER MAIN_LAYER FRONT_LAYER POST_MODE VGA_PREVIEW UPDATE", "SNAPSHOT"},
    {"RENDERER*BACK_LAYER", "STAGE", "SET_OBJECT GET_OBJECT"},
    {"RENDERER*MAIN_LAYER", "STAGE", "SET_OBJECT GET_OBJECT"},
    {"RENDERER*FRONT_LAYER", "STAGE", "SET_OBJECT GET_OBJECT"},
    {"MAIN_SCENE", "STAGE", ""},
    {"BACK_SCENE", "STAGE", ""},
    {"FRONT_SCENE", "STAGE", ""},
    {"MAIN_SCENE*STAGE", "", "START STOP CONTINUE"},
    {"EDITOR", "", "CREATE INFO"},
    {"EDITOR*n", "MAIN_LAYER BACK_LAYER FRONT_LAYER GUI_SHORTCUT_ACTIONS", "WINDOW_OPEN_ON_PARENT WINDOW_REPARENT WINDOW_RESIZE WINDOW_CLOSE GET_WINDOW_INFO CLOSE SNAPSHOT"},
    {"CONFIGURATION", "VIDEO DATABASE TREE_COLORS CFG_FILE_PATH DATA_ROOT_DIRECTORY", "GET SET"},
    {"CONFIGURATION*VIDEO", "OUTPUT OUTPUT_INTERLACED", ""},
    {"CONFIGURATION*VIDEO*OUTPUT", "", "GET"},
    {"DATABASE", "", "STATUS LOCK UNLOCK"},
    {"CONSOLE", "", "CLEAR FLUSH REDIRECT"},
    {"TRIO", "ACTIVE", ""},
    {"TRIO*ACTIVE", "", "GET"},
    {"GLOBAL", "IGNORE_GUI_REBUILD", ""},
};

// Enum values of an argument position: "<location> <verb>" → values of the first argument.
struct EnumWords {
    const char *locationVerb;
    const char *values;
    const char *help; // argument names and types
};

const EnumWords kEnums[] = {
    {"MAIN SHOW_COMMANDS", "0 1", "SHOW_COMMANDS <0|1>"},
    {"MAIN ON_AIR", "ON OFF 0 1", "ON_AIR <ON|OFF>"},
    {"MAIN SEND_ANSWER", "0 8 32 126", "SEND_ANSWER <flags>"},
    {"MAIN*OBC_PUSH SET", "0 1 2 4 8 16 31", "SET <flags: 1 directors, 2 dirty, 4 changed, 8 on-air, 16 script output>"},
    {"MAIN*OBC_SESSION ADOPT", "", "ADOPT <token>"},
    {"MAIN*GUI*PID SET", "", "SET <pid>"},
    {"EDITOR CREATE", "SCENE RENDERER", "CREATE <SCENE|RENDERER> <id>"},
    {"SCENE LOAD", "", "LOAD <uuid|path> <-1>"},
    {"SCENE SAVE_AS", "", "SAVE_AS <#S> </folder/name>"},
    {"SCENE CLOSE", "", "CLOSE <#S> DEFAULT"},
    {"SCENE NEW", "", "NEW \"\" \"\""},
    {"RENDERER*MAIN_LAYER SET_OBJECT", "", "SET_OBJECT <#S|SCENE*path|NULL>"},
    {"RENDERER*BACK_LAYER SET_OBJECT", "", "SET_OBJECT <#S|SCENE*path|NULL>"},
    {"RENDERER*FRONT_LAYER SET_OBJECT", "", "SET_OBJECT <#S|SCENE*path|NULL>"},
    {"CONSOLE REDIRECT", "CONSOLE", "REDIRECT <file|CONSOLE>"},
    {"MAIN CLOG", "", "CLOG [<path>]"},
    {"DATABASE LOCK", "", "LOCK <uuid>"},
    {"DATABASE UNLOCK", "", "UNLOCK <uuid>"},
};

const char *const kConsoleWords[] = {"help", "?", "send", "log", "clog", "clear", "flush", "show", "level", "clients", "stats", "quit"};
const char *const kShowWords = "commands internal broadcasts replies";
const char *const kOnOff = "on off";
const char *const kLevels = "trace debug info warning error";

QStringList words(const char *s)
{
    return QString::fromLatin1(s).split(u' ', Qt::SkipEmptyParts);
}

const LocationWords *locationWords(const QString &location)
{
    for (const LocationWords &l : kLocations)
        if (location == QLatin1String(l.location))
            return &l;
    // EDITOR*<number> → the EDITOR*n row.
    if (location.startsWith(QLatin1String("EDITOR*"))) {
        const QString tail = location.section(u'*', 1);
        bool numeric = false;
        tail.toInt(&numeric);
        if (numeric)
            for (const LocationWords &l : kLocations)
                if (QLatin1String(l.location) == QLatin1String("EDITOR*n"))
                    return &l;
    }
    return nullptr;
}

void addMatching(QList<Commands::Candidate> &out, const QStringList &pool, const QString &typed, Commands::Candidate::Kind kind)
{
    for (const QString &w : pool)
        if (w.startsWith(typed, Qt::CaseInsensitive))
            out.append({w, kind});
}

} // namespace

Commands::Commands(Hooks hooks) : m_hooks(std::move(hooks)) {}

QString Commands::helpText()
{
    return QStringLiteral(
        "console commands:\n"
        "  ?, help                         this list\n"
        "  send <command>                  execute an engine command as the console client and print the answer\n"
        "  send -1 <command>               fire and forget\n"
        "  log <file> | log off            copy all console output to a file / stop\n"
        "  clog [<path>]                   write a snapshot (banner, state, command trace, last lines)\n"
        "  clear                           clear the window's scroll-back (files keep everything)\n"
        "  flush                           flush the file sinks\n"
        "  show commands|internal|broadcasts|replies on|off\n"
        "  level trace|debug|info|warning|error\n"
        "  clients                         the connected clients (MAIN*OBC_CLIENTS GET)\n"
        "  stats                           the latest statistics line\n"
        "  quit                            clean shutdown");
}

void Commands::print(const QString &text, Level level)
{
    for (const QString &l : text.split(u'\n'))
        log(Kind::Console, level, l, Channel::Console);
}

void Commands::execute(const QString &lineIn)
{
    const QString line = lineIn.trimmed();
    if (line.isEmpty())
        return;
    if (m_confirmQuit) {
        m_confirmQuit = false;
        if (line.compare(QLatin1String("y"), Qt::CaseInsensitive) == 0 || line.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) {
            if (m_hooks.quit)
                m_hooks.quit();
        } else {
            print(QStringLiteral("quit cancelled"));
        }
        return;
    }
    log(Kind::Console, Level::Info, QStringLiteral("# ") + line, Channel::Console);
    const QString word = line.section(u' ', 0, 0).toLower();
    const QString rest = line.section(u' ', 1).trimmed();
    if (word == QLatin1String("?") || word == QLatin1String("help")) {
        print(helpText());
    } else if (word == QLatin1String("send")) {
        if (rest.isEmpty()) {
            print(QStringLiteral("usage: send [-1] <command>"), Level::Warning);
            return;
        }
        bool silent = false;
        QString command = rest;
        if (command.startsWith(QLatin1String("-1 "))) {
            silent = true;
            command = command.mid(3).trimmed();
        }
        if (!m_hooks.send) {
            print(QStringLiteral("send: no engine"), Level::Error);
            return;
        }
        m_hooks.send(command, silent, [silent](const QString &answer, bool error) {
            if (silent)
                return;
            if (error) {
                log(Kind::Console, Level::Error, QStringLiteral("answer ") + answer, Channel::Console);
                return;
            }
            // SC§5.1 (and the documented `CONSOLE: answer <…>` form): multi-line payloads indented.
            const QStringList lines = answer.split(u'\n');
            log(Kind::Console, Level::Info, QStringLiteral("answer <%1>").arg(lines.value(0) + (lines.size() > 1 ? QString() : QString())), Channel::Console);
            for (qsizetype i = 1; i < lines.size(); ++i)
                if (!(i == lines.size() - 1 && lines[i].isEmpty()))
                    log(Kind::Console, Level::Info, QStringLiteral("    ") + lines[i], Channel::Console);
        });
    } else if (word == QLatin1String("log")) {
        if (rest.isEmpty() || rest.compare(QLatin1String("off"), Qt::CaseInsensitive) == 0) {
            Log::instance().setCopyFile(QString());
            print(QStringLiteral("log copy off"));
        } else {
            QString e;
            if (Log::instance().setCopyFile(rest, &e))
                print(QStringLiteral("console output copied to %1").arg(rest));
            else
                print(e, Level::Error);
        }
    } else if (word == QLatin1String("clog")) {
        const QString path = Log::instance().writeSnapshot(rest);
        if (path.isEmpty())
            print(QStringLiteral("clog: cannot write the snapshot"), Level::Error);
        else
            print(QStringLiteral("snapshot written to %1").arg(path));
    } else if (word == QLatin1String("clear")) {
        Log::instance().clear();
    } else if (word == QLatin1String("flush")) {
        Log::instance().flushFiles();
        print(QStringLiteral("files flushed"));
    } else if (word == QLatin1String("show")) {
        const QString what = rest.section(u' ', 0, 0).toLower();
        const QString state = rest.section(u' ', 1, 1).toLower();
        const bool on = state == QLatin1String("on") || state == QLatin1String("1");
        if ((state != QLatin1String("on") && state != QLatin1String("off") && state != QLatin1String("1") && state != QLatin1String("0"))
            || !words(kShowWords).contains(what)) {
            print(QStringLiteral("usage: show commands|internal|broadcasts|replies on|off"), Level::Warning);
            return;
        }
        if (what == QLatin1String("commands") && m_hooks.showCommands)
            m_hooks.showCommands(on);
        else if (what == QLatin1String("internal") && m_hooks.showInternal)
            m_hooks.showInternal(on);
        else if (what == QLatin1String("broadcasts") && m_hooks.showBroadcasts)
            m_hooks.showBroadcasts(on);
        else if (what == QLatin1String("replies") && m_hooks.showReplies)
            m_hooks.showReplies(on);
        print(QStringLiteral("show %1 %2").arg(what, on ? QStringLiteral("on") : QStringLiteral("off")));
    } else if (word == QLatin1String("level")) {
        const QString l = rest.toLower();
        const QStringList levels = words(kLevels);
        const int i = int(levels.indexOf(l));
        if (i < 0) {
            print(QStringLiteral("usage: level trace|debug|info|warning|error"), Level::Warning);
            return;
        }
        if (m_hooks.setLevel)
            m_hooks.setLevel(Level(i));
        print(QStringLiteral("level %1").arg(l));
    } else if (word == QLatin1String("clients")) {
        if (m_hooks.send)
            m_hooks.send(QStringLiteral("MAIN*OBC_CLIENTS GET"), false, [](const QString &answer, bool error) {
                if (error) {
                    log(Kind::Console, Level::Error, answer, Channel::Console);
                    return;
                }
                log(Kind::Console, Level::Info, QStringLiteral("client channel peer since commands owner"), Channel::Console);
                for (const QString &l : answer.split(u'\n', Qt::SkipEmptyParts))
                    log(Kind::Console, Level::Info, QStringLiteral("  ") + l, Channel::Console);
            });
    } else if (word == QLatin1String("stats")) {
        print(m_hooks.stats ? m_hooks.stats() : QStringLiteral("no statistics yet"));
    } else if (word == QLatin1String("quit")) {
        if (m_hooks.onAir && m_hooks.onAir()) {
            m_confirmQuit = true;
            print(QStringLiteral("The renderer is on air. Quit? (y/N)"), Level::Warning);
            return;
        }
        if (m_hooks.quit)
            m_hooks.quit();
    } else {
        print(QStringLiteral("unknown console command \"%1\" (? for help; use send <command> for engine commands)").arg(word), Level::Warning);
    }
}

QList<Commands::Candidate> Commands::complete(const QString &line, int cursor, int *wordStart, int *wordEnd)
{
    cursor = qBound(0, cursor, int(line.size()));
    int start = cursor;
    while (start > 0 && !line[start - 1].isSpace())
        --start;
    int end = cursor;
    while (end < line.size() && !line[end].isSpace())
        ++end;
    if (wordStart)
        *wordStart = start;
    if (wordEnd)
        *wordEnd = end;
    const QString typed = line.mid(start, cursor - start);
    const QString before = line.left(start).trimmed();
    QList<Candidate> out;
    if (before.isEmpty()) {
        QStringList pool;
        for (const char *w : kConsoleWords)
            pool << QLatin1String(w);
        addMatching(out, pool, typed, Candidate::Kind::Command);
        return out;
    }
    const QString first = before.section(u' ', 0, 0).toLower();
    if (first == QLatin1String("show")) {
        const QString second = before.section(u' ', 1, 1);
        addMatching(out, words(second.isEmpty() ? kShowWords : kOnOff), typed, Candidate::Kind::Enum);
        return out;
    }
    if (first == QLatin1String("level")) {
        addMatching(out, words(kLevels), typed, Candidate::Kind::Enum);
        return out;
    }
    if (first != QLatin1String("send"))
        return out;
    // After `send`: the location, then the verb, then the first argument's values.
    QStringList parts = before.mid(4).trimmed().split(u' ', Qt::SkipEmptyParts);
    if (!parts.isEmpty() && parts.first() == QLatin1String("-1"))
        parts.removeFirst();
    if (parts.isEmpty()) {
        // The location word: `MAIN*OBC_` completes sub-locations of MAIN.
        const qsizetype star = typed.lastIndexOf(u'*');
        const QString base = star >= 0 ? typed.left(star) : QString();
        const QString tail = star >= 0 ? typed.mid(star + 1) : typed;
        if (const LocationWords *l = locationWords(base)) {
            for (const QString &s : words(l->subs))
                if (s.startsWith(tail, Qt::CaseInsensitive))
                    out.append({base.isEmpty() ? s : base + u'*' + s, Candidate::Kind::Sub});
            if (!base.isEmpty())
                for (const QString &v : words(l->verbs))
                    if (v.startsWith(tail, Qt::CaseInsensitive))
                        out.append({v, Candidate::Kind::Command}); // `MAIN*VERSION` is not a location; the verb is offered as a hint
        }
        return out;
    }
    const QString location = parts.first();
    if (parts.size() == 1) {
        if (const LocationWords *l = locationWords(location))
            addMatching(out, words(l->verbs), typed, Candidate::Kind::Command);
        return out;
    }
    const QString verb = parts.value(1);
    QString key = location + u' ' + verb;
    if (location.startsWith(QLatin1String("EDITOR*")))
        key = QStringLiteral("EDITOR*n ") + verb;
    for (const EnumWords &e : kEnums) {
        if (key != QLatin1String(e.locationVerb))
            continue;
        if (parts.size() == 2)
            addMatching(out, words(e.values), typed, Candidate::Kind::Enum);
        out.append({QString::fromLatin1(e.help), Candidate::Kind::Help});
        break;
    }
    return out;
}

QString Commands::caseCorrected(const QString &line)
{
    // Words after `send` that match a known location / verb case-insensitively take its case.
    QStringList parts = line.split(u' ');
    if (parts.isEmpty() || parts.first().compare(QLatin1String("send"), Qt::CaseInsensitive) != 0)
        return line;
    int i = 1;
    if (parts.value(i) == QLatin1String("-1"))
        ++i;
    if (i < parts.size()) {
        // The location, step by step.
        QStringList steps = parts[i].split(u'*');
        QString base;
        for (QString &s : steps) {
            if (const LocationWords *l = locationWords(base))
                for (const QString &k : words(l->subs))
                    if (k.compare(s, Qt::CaseInsensitive) == 0)
                        s = k;
            base = base.isEmpty() ? s : base + u'*' + s;
        }
        parts[i] = steps.join(u'*');
        if (i + 1 < parts.size())
            if (const LocationWords *l = locationWords(parts[i]))
                for (const QString &v : words(l->verbs))
                    if (v.compare(parts[i + 1], Qt::CaseInsensitive) == 0)
                        parts[i + 1] = v;
    }
    return parts.join(u' ');
}

} // namespace obc::console
