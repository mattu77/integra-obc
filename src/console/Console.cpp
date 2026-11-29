#include "Console.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QTimer>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef Q_OS_WIN
#include <windows.h>
#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif
#endif

namespace obc::console {

// --- names ---------------------------------------------------------------------------------------

char levelLetter(Level level)
{
    switch (level) {
    case Level::Trace:
        return 'T';
    case Level::Debug:
        return 'D';
    case Level::Info:
        return 'I';
    case Level::Warning:
        return 'W';
    case Level::Error:
        return 'E';
    case Level::Critical:
        return 'F';
    case Level::Command:
        return 'C';
    }
    return 'I';
}

const char *levelName(Level level)
{
    switch (level) {
    case Level::Trace:
        return "trace";
    case Level::Debug:
        return "debug";
    case Level::Info:
        return "info";
    case Level::Warning:
        return "warning";
    case Level::Error:
        return "error";
    case Level::Critical:
        return "critical";
    case Level::Command:
        return "command";
    }
    return "info";
}

const char *kindName(Kind kind)
{
    static const char *const names[] = {"system", "connection", "command", "internal", "broadcast", "error", "scene", "hub", "onair",
                                        "script", "resource", "stats", "console"};
    return names[quint8(kind) < std::size(names) ? quint8(kind) : 0];
}

const char *channelName(Channel ch)
{
    static const char *const names[] = {"system", "6999", "6998", "6100", "view", "script", "console"};
    return names[quint8(ch) < std::size(names) ? quint8(ch) : 0];
}

const char *channelPrefix(Channel ch, Kind kind)
{
    if (kind == Kind::Internal)
        return "int";
    switch (ch) {
    case Channel::Gui:
    case Channel::Binary:
        return "GUI";
    case Channel::External:
        return "6100";
    case Channel::View:
        return "view";
    case Channel::Script:
        return "script";
    case Channel::Console:
        return "console";
    case Channel::System:
        break;
    }
    return "system";
}

QString prefix(qint64 timeMs, Level level)
{
    // SC§1.3: local time, milliseconds, the one-letter level.
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(timeMs);
    return QStringLiteral("[%1] [%2]: ").arg(t.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))).arg(QLatin1Char(levelLetter(level)));
}

namespace {
std::atomic<bool> g_originalCommandFormat{true};
}

void setOriginalCommandFormat(bool on)
{
    g_originalCommandFormat.store(on, std::memory_order_relaxed);
}

Level displayLevel(Level level)
{
    return level == Level::Command && g_originalCommandFormat.load(std::memory_order_relaxed) ? Level::Info : level;
}

QString formatLine(const Line &line)
{
    return prefix(line.timeMs, displayLevel(line.level)) + line.text;
}

QString truncated(const QString &text, int maxBytes)
{
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes)
        return text;
    // Cut on a character boundary.
    qsizetype cut = maxBytes;
    while (cut > 0 && (quint8(utf8[cut]) & 0xC0) == 0x80)
        --cut;
    return QString::fromUtf8(utf8.left(cut)) + QStringLiteral(" …(+%1 B)").arg(utf8.size() - cut);
}

// --- the rings (SC§6 rule 2) --------------------------------------------------------------------

namespace {

constexpr int kSlotText = 4096 + 64;  // console.maxLineBytes plus the marker; longer text is cut first
constexpr quint32 kRingSlots = 512;   // per producer thread (power of two)
constexpr int kCrashLines = 2000;     // SC§5.3: the last 2 000 console lines
constexpr int kCrashLineBytes = 512;
constexpr int kCrashTraceRows = 500;
constexpr int kCrashTraceBytes = 768;

struct Slot {
    qint64 timeMs = 0;
    Level level = Level::Info;
    Kind kind = Kind::System;
    Channel channel = Channel::System;
    quint32 client = 0;
    quint8 colour = 0;
    quint8 record = 0;  // 0 line, 1 command event, 2 broadcast, 3 command failed
    quint32 textLen = 0;
    char text[kSlotText];
};

// Single producer (the owning thread), single consumer (the console thread).
class Ring
{
public:
    Ring() : m_slots(kRingSlots) {}
    bool push(const Slot &s)
    {
        const quint32 head = m_head.load(std::memory_order_relaxed);
        const quint32 tail = m_tail.load(std::memory_order_acquire);
        if (head - tail >= kRingSlots) {
            m_dropped.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        Slot &dst = m_slots[head & (kRingSlots - 1)];
        std::memcpy(&dst, &s, offsetof(Slot, text) + s.textLen);
        m_head.store(head + 1, std::memory_order_release);
        return true;
    }
    bool pop(Slot &out)
    {
        const quint32 tail = m_tail.load(std::memory_order_relaxed);
        const quint32 head = m_head.load(std::memory_order_acquire);
        if (tail == head)
            return false;
        const Slot &src = m_slots[tail & (kRingSlots - 1)];
        std::memcpy(&out, &src, offsetof(Slot, text) + src.textLen);
        m_tail.store(tail + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return m_tail.load(std::memory_order_acquire) == m_head.load(std::memory_order_acquire); }
    quint64 takeDropped() { return m_dropped.exchange(0, std::memory_order_relaxed); }
    std::atomic<bool> retired{false};

private:
    std::vector<Slot> m_slots;
    std::atomic<quint32> m_head{0};
    std::atomic<quint32> m_tail{0};
    std::atomic<quint64> m_dropped{0};
};

struct Registry {
    std::mutex mutex;
    std::vector<std::shared_ptr<Ring>> rings;
    std::atomic<quint64> produced{0};
    std::atomic<bool> commandsWanted{false};
    std::atomic<bool> running{false};
    std::atomic<int> maxLineBytes{4096};
};

Registry &registry()
{
    static Registry *r = new Registry; // never destroyed: threads may log at exit
    return *r;
}

struct ThreadRing {
    std::shared_ptr<Ring> ring;
    ~ThreadRing()
    {
        if (ring)
            ring->retired = true; // drained once more, then forgotten
    }
};

Ring &threadRing()
{
    thread_local ThreadRing t;
    if (!t.ring) {
        t.ring = std::make_shared<Ring>();
        Registry &r = registry();
        std::lock_guard<std::mutex> lock(r.mutex);
        r.rings.push_back(t.ring);
    }
    return *t.ring;
}

void fillText(Slot &s, const QByteArray &utf8)
{
    const qsizetype n = std::min<qsizetype>(utf8.size(), kSlotText);
    std::memcpy(s.text, utf8.constData(), size_t(n));
    s.textLen = quint32(n);
}

// Synchronous fallback before the console thread runs (early start-up, tests).
void writeDirect(const Line &line)
{
    const QByteArray b = formatLine(line).toUtf8() + '\n';
    [[maybe_unused]] const ssize_t n = ::write(2, b.constData(), size_t(b.size()));
}

QByteArray joinFields(const QList<QByteArray> &fields)
{
    return fields.join('\x1f');
}

// --- crash buffers (static, filled by the console thread; read by the handler) --------------------
char g_crashLines[kCrashLines][kCrashLineBytes];
std::atomic<int> g_crashNext{0};
std::atomic<int> g_crashCount{0};
char g_crashTrace[kCrashTraceRows][kCrashTraceBytes];
std::atomic<int> g_crashTraceNext{0};
std::atomic<int> g_crashTraceCount{0};
char g_crashBanner[8192];
char g_crashState[8192];
char g_crashDir[1024];
char g_crashInstance[32];

void putCrashLine(const QByteArray &utf8)
{
    const int i = g_crashNext.load(std::memory_order_relaxed);
    const int n = int(std::min<qsizetype>(utf8.size(), kCrashLineBytes - 1));
    std::memcpy(g_crashLines[i], utf8.constData(), size_t(n));
    g_crashLines[i][n] = '\n';
    g_crashNext.store((i + 1) % kCrashLines, std::memory_order_relaxed);
    if (g_crashCount.load(std::memory_order_relaxed) < kCrashLines)
        g_crashCount.fetch_add(1, std::memory_order_relaxed);
}

void putCrashTrace(const QByteArray &utf8)
{
    const int i = g_crashTraceNext.load(std::memory_order_relaxed);
    const int n = int(std::min<qsizetype>(utf8.size(), kCrashTraceBytes - 1));
    std::memcpy(g_crashTrace[i], utf8.constData(), size_t(n));
    g_crashTrace[i][n] = '\n';
    g_crashTraceNext.store((i + 1) % kCrashTraceRows, std::memory_order_relaxed);
    if (g_crashTraceCount.load(std::memory_order_relaxed) < kCrashTraceRows)
        g_crashTraceCount.fetch_add(1, std::memory_order_relaxed);
}

void safeWrite(int fd, const char *s, size_t n)
{
    while (n > 0) {
        const ssize_t w = ::write(fd, s, n);
        if (w <= 0)
            return;
        s += w;
        n -= size_t(w);
    }
}

void safeWriteStr(int fd, const char *s)
{
    safeWrite(fd, s, std::strlen(s));
}

size_t safeNumber(char *out, unsigned long long v)
{
    char tmp[24];
    size_t n = 0;
    do {
        tmp[n++] = char('0' + v % 10);
        v /= 10;
    } while (v);
    for (size_t i = 0; i < n; ++i)
        out[i] = tmp[n - 1 - i];
    out[n] = 0;
    return n;
}

void crashHandler(int sig)
{
    // Async-signal-safe only: open / write / time, pre-formatted buffers.
    char path[1400];
    std::strncpy(path, g_crashDir, sizeof path - 1);
    path[sizeof path - 1] = 0;
    std::strncat(path, "/renderer-", sizeof path - std::strlen(path) - 1);
    std::strncat(path, g_crashInstance, sizeof path - std::strlen(path) - 1);
    std::strncat(path, "-crash-", sizeof path - std::strlen(path) - 1);
    char num[24];
    safeNumber(num, (unsigned long long)::time(nullptr));
    std::strncat(path, num, sizeof path - std::strlen(path) - 1);
    std::strncat(path, ".log", sizeof path - std::strlen(path) - 1);
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        safeWriteStr(fd, "OBC Renderer crash log\nsignal ");
        safeNumber(num, (unsigned long long)sig);
        safeWriteStr(fd, num);
        safeWriteStr(fd, "\n\n--- banner ---\n");
        safeWriteStr(fd, g_crashBanner);
        safeWriteStr(fd, "\n--- state ---\n");
        safeWriteStr(fd, g_crashState);
        safeWriteStr(fd, "\n--- command trace (oldest first) ---\n");
        const int tc = g_crashTraceCount.load(std::memory_order_relaxed);
        const int tn = g_crashTraceNext.load(std::memory_order_relaxed);
        for (int k = 0; k < tc; ++k) {
            const int i = (tn - tc + k + kCrashTraceRows) % kCrashTraceRows;
            const char *row = g_crashTrace[i];
            const char *nl = static_cast<const char *>(std::memchr(row, '\n', kCrashTraceBytes));
            safeWrite(fd, row, nl ? size_t(nl - row + 1) : size_t(kCrashTraceBytes));
        }
        safeWriteStr(fd, "\n--- console (oldest first) ---\n");
        const int lc = g_crashCount.load(std::memory_order_relaxed);
        const int ln = g_crashNext.load(std::memory_order_relaxed);
        for (int k = 0; k < lc; ++k) {
            const int i = (ln - lc + k + kCrashLines) % kCrashLines;
            const char *row = g_crashLines[i];
            const char *nl = static_cast<const char *>(std::memchr(row, '\n', kCrashLineBytes));
            safeWrite(fd, row, nl ? size_t(nl - row + 1) : size_t(kCrashLineBytes));
        }
        ::close(fd);
        safeWriteStr(2, "obc-renderer: crash log written to ");
        safeWriteStr(2, path);
        safeWriteStr(2, "\n");
    }
#ifdef Q_OS_WIN
    // The default action of raise() is exit code 3, which means "a port is taken" (SL§3.3).
    // An NTSTATUS failure code is what QProcess reports as a crash.
    const UINT status = sig == SIGSEGV ? 0xC0000005u : sig == SIGILL ? 0xC000001Du : sig == SIGFPE ? 0xC0000090u : 0xC0000409u;
    TerminateProcess(GetCurrentProcess(), status);
#endif
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

// --- the file sink (OO§6.4 format, rotated) ----------------------------------------------------
class FileSink
{
public:
    void open(const QString &path)
    {
        m_path = path;
        if (path.isEmpty())
            return;
        QDir().mkpath(QFileInfo(path).absolutePath());
        m_file.setFileName(path);
        if (!m_file.open(QIODevice::Append | QIODevice::WriteOnly))
            std::fprintf(stderr, "console: cannot open log file %s\n", qPrintable(path));
    }
    bool isOpen() const { return m_file.isOpen(); }
    void write(const QByteArray &bytes)
    {
        if (!m_file.isOpen())
            return;
        m_file.write(bytes);
        if (m_file.size() > kLimit)
            rotate();
    }
    void flush()
    {
        if (m_file.isOpen())
            m_file.flush();
    }
    void close()
    {
        if (m_file.isOpen())
            m_file.close();
    }
    QString path() const { return m_path; }

private:
    static constexpr qint64 kLimit = 10 * 1024 * 1024;
    static constexpr int kFiles = 10;
    void rotate()
    {
        m_file.close();
        QFile::remove(m_path + QStringLiteral(".%1").arg(kFiles - 1));
        for (int i = kFiles - 2; i >= 1; --i)
            QFile::rename(m_path + QStringLiteral(".%1").arg(i), m_path + QStringLiteral(".%1").arg(i + 1));
        QFile::rename(m_path, m_path + QStringLiteral(".1"));
        m_file.setFileName(m_path);
        if (!m_file.open(QIODevice::Append | QIODevice::WriteOnly))
            std::fprintf(stderr, "console: cannot reopen log file %s\n", qPrintable(m_path));
    }
    QString m_path;
    QFile m_file;
};

struct TraceEntry {
    qint64 timeMs = 0;
    qint64 frame = -1;
    Channel channel = Channel::Gui;
    quint32 client = 0;
    QString id, request, reply;
    qint64 durationUs = 0;
    bool error = false;
    bool internal = false;
    QString origin;
};

QtMsgType g_qtMinimum = QtInfoMsg;

Level levelOf(QtMsgType t)
{
    switch (t) {
    case QtDebugMsg:
        return Level::Debug;
    case QtInfoMsg:
        return Level::Info;
    case QtWarningMsg:
        return Level::Warning;
    case QtCriticalMsg:
        return Level::Error;
    case QtFatalMsg:
        return Level::Critical;
    }
    return Level::Info;
}

void qtHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    // Every Qt category line is a `system` line; debug lines only at log.level debug.
    if (type == QtDebugMsg && g_qtMinimum != QtDebugMsg)
        return;
    const QString cat = ctx.category && *ctx.category && std::strcmp(ctx.category, "default") != 0 ? QString::fromLatin1(ctx.category) : QString();
    Kind kind = Kind::System;
    if (cat == QLatin1String("obc.stats"))
        kind = Kind::Stats;
    else if (cat.startsWith(QLatin1String("obc.native.script")) || cat == QLatin1String("obc.script"))
        kind = Kind::Script;
    log(kind, levelOf(type), msg, Channel::System);
    if (type == QtFatalMsg) {
        Log::instance().stop();
        std::abort();
    }
}

} // namespace

// --- producers -----------------------------------------------------------------------------------

void log(Kind kind, Level level, const QString &text, Channel channel, quint32 client, quint8 colour)
{
    Registry &r = registry();
    r.produced.fetch_add(1, std::memory_order_relaxed);
    if (!r.running.load(std::memory_order_acquire)) {
        Line l;
        l.timeMs = QDateTime::currentMSecsSinceEpoch();
        l.level = level;
        l.kind = kind;
        l.channel = channel;
        l.client = client;
        l.text = text;
        if (level != Level::Debug && level != Level::Trace && level != Level::Command)
            writeDirect(l);
        return;
    }
    Slot s;
    s.timeMs = QDateTime::currentMSecsSinceEpoch();
    s.level = level;
    s.kind = kind;
    s.channel = channel;
    s.client = client;
    s.colour = colour;
    s.record = 0;
    fillText(s, truncated(text, r.maxLineBytes.load(std::memory_order_relaxed)).toUtf8());
    threadRing().push(s);
}

bool commandsWanted()
{
    return registry().commandsWanted.load(std::memory_order_relaxed);
}

void traceCommand(const CommandEvent &e)
{
    Registry &r = registry();
    if (!r.running.load(std::memory_order_acquire))
        return;
    const int max = r.maxLineBytes.load(std::memory_order_relaxed);
    Slot s;
    s.timeMs = QDateTime::currentMSecsSinceEpoch();
    s.level = Level::Command;
    s.kind = e.internal ? Kind::Internal : Kind::Command;
    s.channel = e.channel;
    s.client = e.client;
    s.record = 1;
    // Fields: id, silent, error, durationUs, frame, origin, request, reply (each cut to maxLineBytes / 2 so both fit).
    const int half = std::max(256, max / 2 - 64);
    fillText(s, joinFields({e.id.toUtf8(), e.silent ? "1" : "0", e.error ? "1" : "0", QByteArray::number(e.durationUs), QByteArray::number(e.frame),
                            e.origin.toUtf8(), truncated(e.request, half).toUtf8(), truncated(e.reply, half).toUtf8()}));
    threadRing().push(s);
}

void traceBroadcast(Channel channel, const QString &payload, int recipients)
{
    Registry &r = registry();
    if (!r.running.load(std::memory_order_acquire) || !r.commandsWanted.load(std::memory_order_relaxed))
        return;
    Slot s;
    s.timeMs = QDateTime::currentMSecsSinceEpoch();
    s.level = Level::Command;
    s.kind = Kind::Broadcast;
    s.channel = channel;
    s.client = quint32(recipients);
    s.record = 2;
    fillText(s, truncated(payload, r.maxLineBytes.load(std::memory_order_relaxed)).toUtf8());
    threadRing().push(s);
}

void commandFailed(Channel channel, quint32 client, const QString &command, const QString &reason)
{
    // SC§3 `error`: `#<client> <channel> failed to process command <VERB>` and
    // `    possible cause: <reason>, at location <LOCATION>` (always).
    const QString trimmed = command.trimmed();
    const QString location = trimmed.section(u' ', 0, 0);
    QString verb = trimmed.section(u' ', 1, 1);
    if (verb.isEmpty())
        verb = location;
    const QString who = client ? QStringLiteral("#%1 %2 ").arg(client).arg(QLatin1String(channelName(channel))) : QString();
    Registry &r = registry();
    if (!r.running.load(std::memory_order_acquire)) {
        log(Kind::Error, Level::Error, who + QStringLiteral("failed to process command ") + verb, channel, client);
        log(Kind::Error, Level::Info, QStringLiteral("    possible cause: %1, at location %2").arg(reason, location), channel, client);
        return;
    }
    Slot s;
    s.timeMs = QDateTime::currentMSecsSinceEpoch();
    s.level = Level::Error;
    s.kind = Kind::Error;
    s.channel = channel;
    s.client = client;
    s.record = 3;
    fillText(s, joinFields({(who + QStringLiteral("failed to process command ") + verb).toUtf8(),
                            truncated(QStringLiteral("    possible cause: %1, at location %2").arg(reason, location), r.maxLineBytes.load()).toUtf8()}));
    threadRing().push(s);
}

// --- the console thread ---------------------------------------------------------------------------

struct Log::Impl {
    Log *q = nullptr;
    QThread *thread = nullptr;
    QTimer *timer = nullptr; // lives in the thread
    mutable QMutex storeMutex;
    std::deque<Line> store;
    quint64 first = 0;
    qint64 storeBytes = 0;
    std::atomic<quint64> revision{0};
    std::atomic<quint64> clears{0};
    std::atomic<bool> showCommands{false}, showInternal{false}, showBroadcasts{false};
    std::atomic<quint64> dropped{0};
    // Sinks (console thread only, except the copy-file switch under copyMutex).
    FileSink file;
    QMutex copyMutex;
    FileSink copy;
    bool streamTty = false;
    bool journal = false;
    // Trace (console thread writes; snapshots read under traceMutex).
    mutable QMutex traceMutex;
    std::deque<TraceEntry> trace;
    qint64 lastTraceMs = 0;
    QStringList banner, state;
    std::function<QStringList()> timings;
    qint64 lastSignalMs = 0;
    bool signalPending = false;
    QDateTime startedAt;

    void drain();
    void handle(const Slot &s, const QByteArray &utf8);
    void emitLine(Line line, bool file, bool stream);
    void appendStore(const Line &line);
    void writeStream(const Line &line);
    void writeFile(const Line &line);
    void writeCopy(const Line &line);
    QString traceTable() const;
};

Log &Log::instance()
{
    static Log *l = new Log; // outlives static destruction (threads may log at exit)
    return *l;
}

Log::Log() : d(std::make_unique<Impl>())
{
    d->q = this;
}

Log::~Log()
{
    stop();
}

QString Log::defaultStateDir()
{
    QString s = qEnvironmentVariable("XDG_STATE_HOME");
    if (s.isEmpty())
        s = QDir::homePath() + QStringLiteral("/.local/state");
    return s + QStringLiteral("/obc");
}

void Log::start(const Options &options)
{
    if (m_running.load())
        return;
    m_options = options;
    setOriginalCommandFormat(options.originalCommandFormat);
    Registry &r = registry();
    r.maxLineBytes = options.maxLineBytes;
    d->showCommands = options.showCommands;
    d->showInternal = options.showInternal;
    d->showBroadcasts = options.showBroadcasts;
    r.commandsWanted = options.showCommands || options.showInternal || options.showBroadcasts || options.fileCommands;
    d->streamTty = ::isatty(2);
    // SC§7: the journal's format only when stderr really is the journal stream
    // (JOURNAL_STREAM names its device:inode; a desktop session may export it too).
    d->journal = false;
    if (const QByteArray js = qgetenv("JOURNAL_STREAM"); js.contains(':')) {
        struct stat st {};
        if (::fstat(2, &st) == 0 && js == QByteArray::number(qulonglong(st.st_dev)) + ':' + QByteArray::number(qulonglong(st.st_ino)))
            d->journal = true;
    }
    d->startedAt = QDateTime::currentDateTime();
    d->file.open(options.logFile);
    g_qtMinimum = options.streamLevel <= Level::Debug ? QtDebugMsg : QtInfoMsg;
    if (g_qtMinimum == QtDebugMsg)
        QLoggingCategory::setFilterRules(QStringLiteral("obc.*.debug=true"));

    d->thread = new QThread;
    d->thread->setObjectName(QStringLiteral("obc-console"));
    d->timer = new QTimer;
    d->timer->setInterval(5); // SC§6 rule 4
    d->timer->moveToThread(d->thread);
    QObject::connect(d->timer, &QTimer::timeout, d->timer, [this] { d->drain(); });
    QObject::connect(d->thread, &QThread::started, d->timer, [this] { d->timer->start(); });
    QObject::connect(d->thread, &QThread::finished, d->timer, &QObject::deleteLater);
    d->thread->start(QThread::LowPriority);
    r.running.store(true, std::memory_order_release);
    m_running = true;
    qInstallMessageHandler(qtHandler);
}

void Log::stop()
{
    if (!m_running.exchange(false))
        return;
    qInstallMessageHandler(nullptr);
    registry().running.store(false, std::memory_order_release);
    // One last drain on the console thread, then the sinks close.
    QMetaObject::invokeMethod(d->timer, [this] {
        d->timer->stop();
        d->drain();
        d->file.flush();
        d->file.close();
        QMutexLocker lock(&d->copyMutex);
        d->copy.flush();
        d->copy.close();
    }, Qt::BlockingQueuedConnection);
    d->thread->quit();
    d->thread->wait();
    delete d->thread;
    d->thread = nullptr;
    d->timer = nullptr;
}

void Log::setShowCommands(bool on)
{
    d->showCommands = on;
    registry().commandsWanted = on || d->showInternal || d->showBroadcasts || m_options.fileCommands;
}

bool Log::showCommands() const
{
    return d->showCommands;
}

void Log::setShowInternal(bool on)
{
    d->showInternal = on;
    registry().commandsWanted = on || d->showCommands || d->showBroadcasts || m_options.fileCommands;
}

void Log::setShowBroadcasts(bool on)
{
    d->showBroadcasts = on;
    registry().commandsWanted = on || d->showCommands || d->showInternal || m_options.fileCommands;
}

bool Log::showInternal() const
{
    return d->showInternal;
}

bool Log::showBroadcasts() const
{
    return d->showBroadcasts;
}

int Log::lineCount() const
{
    QMutexLocker lock(&d->storeMutex);
    return int(d->store.size());
}

quint64 Log::firstLineIndex() const
{
    QMutexLocker lock(&d->storeMutex);
    return d->first;
}

QList<Line> Log::lines(quint64 from, int count) const
{
    QMutexLocker lock(&d->storeMutex);
    QList<Line> out;
    if (from < d->first)
        from = d->first;
    for (quint64 i = from; i < d->first + d->store.size() && out.size() < count; ++i)
        out.append(d->store[size_t(i - d->first)]);
    return out;
}

quint64 Log::revision() const
{
    return d->revision.load();
}

void Log::clear()
{
    QMutexLocker lock(&d->storeMutex);
    d->first += d->store.size();
    d->store.clear();
    d->storeBytes = 0;
    ++d->clears;
    ++d->revision;
}

quint64 Log::clearCount() const
{
    return d->clears.load();
}

bool Log::setCopyFile(const QString &path, QString *error)
{
    QMutexLocker lock(&d->copyMutex);
    d->copy.flush();
    d->copy.close();
    if (path.isEmpty())
        return true;
    d->copy.open(path);
    if (!d->copy.isOpen()) {
        if (error)
            *error = QStringLiteral("cannot open %1").arg(path);
        return false;
    }
    return true;
}

QString Log::copyFile() const
{
    QMutexLocker lock(&d->copyMutex);
    return d->copy.isOpen() ? d->copy.path() : QString();
}

void Log::flushFiles()
{
    if (!m_running)
        return;
    QMetaObject::invokeMethod(d->timer, [this] {
        d->file.flush();
        QMutexLocker lock(&d->copyMutex);
        d->copy.flush();
    }, Qt::BlockingQueuedConnection);
}

void Log::setBanner(const QStringList &lines)
{
    QMutexLocker lock(&d->traceMutex);
    d->banner = lines;
    const QByteArray b = lines.join(u'\n').toUtf8().left(sizeof g_crashBanner - 1);
    std::memcpy(g_crashBanner, b.constData(), size_t(b.size()));
    g_crashBanner[b.size()] = 0;
}

void Log::setTimingsProvider(std::function<QStringList()> provider)
{
    QMutexLocker lock(&d->traceMutex);
    d->timings = std::move(provider);
}

void Log::setStateHeader(const QStringList &lines)
{
    QMutexLocker lock(&d->traceMutex);
    d->state = lines;
    const QByteArray b = lines.join(u'\n').toUtf8().left(sizeof g_crashState - 1);
    std::memcpy(g_crashState, b.constData(), size_t(b.size()));
    g_crashState[b.size()] = 0;
}

QString Log::Impl::traceTable() const
{
    // SC§1.3's columns in OBC's words: SYSCOUNT DELTA FRAME CHANNEL CLIENT ID DURATION COMMAND / REPLY.
    QStringList rows{QStringLiteral("TIME                    DELTA(ms) FRAME   CHANNEL CLIENT ID         DURATION(us) ERR  COMMAND / REPLY")};
    qint64 prev = 0;
    for (const TraceEntry &t : trace) {
        const qint64 delta = prev ? t.timeMs - prev : 0;
        prev = t.timeMs;
        const QString who = t.internal ? t.origin : QStringLiteral("#%1").arg(t.client);
        rows << QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 ---> %9")
                    .arg(QDateTime::fromMSecsSinceEpoch(t.timeMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")))
                    .arg(delta, 9)
                    .arg(t.frame, 7)
                    .arg(QLatin1String(channelName(t.channel)), -7)
                    .arg(who, -6)
                    .arg(t.id, -10)
                    .arg(t.durationUs, 12)
                    .arg(t.error ? QStringLiteral("E") : QStringLiteral("-"), -4)
                    .arg(t.request);
        if (!t.reply.isEmpty() || !t.error)
            rows << QStringLiteral("%1<--- %2").arg(QString(), 95).arg(t.reply);
    }
    return rows.join(u'\n');
}

QString Log::snapshotText() const
{
    QStringList out;
    out << QStringLiteral("OBC Renderer console snapshot %1").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    out << QStringLiteral("uptime %1 s").arg(d->startedAt.secsTo(QDateTime::currentDateTime()));
    {
        QMutexLocker lock(&d->traceMutex);
        out << QString() << QStringLiteral("--- banner ---") << d->banner;
        out << QString() << QStringLiteral("--- state ---") << d->state;
        out << QString() << QStringLiteral("--- command trace (last %1) ---").arg(d->trace.size()) << d->traceTable();
    }
    std::function<QStringList()> timings;
    {
        QMutexLocker lock(&d->traceMutex);
        timings = d->timings;
    }
    if (timings)
        out << QString() << QStringLiteral("--- frame timings ---") << timings();
    {
        QMutexLocker lock(&d->storeMutex);
        const size_t n = std::min<size_t>(d->store.size(), kCrashLines);
        out << QString() << QStringLiteral("--- console (last %1 lines) ---").arg(n);
        for (size_t i = d->store.size() - n; i < d->store.size(); ++i)
            out << formatLine(d->store[i]);
    }
    return out.join(u'\n') + u'\n';
}

QString Log::writeSnapshot(const QString &pathIn)
{
    QString path = pathIn;
    if (path.isEmpty()) {
        const QString dir = (m_options.stateDir.isEmpty() ? defaultStateDir() : m_options.stateDir) + QStringLiteral("/logs");
        QDir().mkpath(dir);
        path = QStringLiteral("%1/obc-renderer-%2_clog_%3.log").arg(dir, m_options.instanceName.isEmpty() ? QStringLiteral("1") : m_options.instanceName,
                                                                   QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    f.write(snapshotText().toUtf8());
    return path;
}

void Log::installCrashHandler()
{
    const QString dir = m_options.stateDir.isEmpty() ? defaultStateDir() : m_options.stateDir;
    QDir().mkpath(dir);
    const QByteArray d8 = dir.toUtf8().left(sizeof g_crashDir - 1);
    std::memcpy(g_crashDir, d8.constData(), size_t(d8.size()));
    g_crashDir[d8.size()] = 0;
    const QByteArray inst = (m_options.instanceName.isEmpty() ? QStringLiteral("1") : m_options.instanceName).toUtf8().left(sizeof g_crashInstance - 1);
    std::memcpy(g_crashInstance, inst.constData(), size_t(inst.size()));
    g_crashInstance[inst.size()] = 0;
#ifdef Q_OS_WIN
    // An access violation is an SEH exception first; the CRT only turns it
    // into SIGSEGV when nobody else filters it, so the log goes from here.
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *) -> LONG {
        crashHandler(SIGSEGV);
        return EXCEPTION_CONTINUE_SEARCH;
    });
    for (int sig : {SIGABRT, SIGFPE, SIGILL})
        ::signal(sig, crashHandler);
#else
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) {
        struct sigaction sa {};
        sa.sa_handler = crashHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESETHAND;
        sigaction(sig, &sa, nullptr);
    }
#endif
}

quint64 Log::dropped() const
{
    return d->dropped.load();
}

quint64 Log::produced() const
{
    return registry().produced.load();
}

// --- console thread --------------------------------------------------------------------------------

void Log::Impl::drain()
{
    std::vector<std::shared_ptr<Ring>> rings;
    {
        Registry &r = registry();
        std::lock_guard<std::mutex> lock(r.mutex);
        rings = r.rings;
    }
    // Compact copies (header + the text actually used), not whole slots.
    struct Rec {
        Slot head;
        QByteArray text;
    };
    std::vector<Rec> batch;
    quint64 lost = 0;
    std::vector<Ring *> retired;
    static thread_local Slot s;
    for (const auto &ring : rings) {
        while (ring->pop(s)) {
            Rec r;
            std::memcpy(static_cast<void *>(&r.head), static_cast<const void *>(&s), offsetof(Slot, text));
            r.text = QByteArray(s.text, qsizetype(s.textLen));
            batch.push_back(std::move(r));
        }
        lost += ring->takeDropped();
        if (ring->retired && ring->empty())
            retired.push_back(ring.get());
    }
    if (!retired.empty()) {
        Registry &r = registry();
        std::lock_guard<std::mutex> lock(r.mutex);
        r.rings.erase(std::remove_if(r.rings.begin(), r.rings.end(),
                                     [&](const std::shared_ptr<Ring> &p) { return std::find(retired.begin(), retired.end(), p.get()) != retired.end(); }),
                      r.rings.end());
    }
    std::stable_sort(batch.begin(), batch.end(), [](const Rec &a, const Rec &b) { return a.head.timeMs < b.head.timeMs; });
    for (const Rec &r : batch)
        handle(r.head, r.text);
    if (lost) {
        dropped += lost;
        Line l;
        l.timeMs = QDateTime::currentMSecsSinceEpoch();
        l.level = Level::Warning;
        l.kind = Kind::System;
        l.text = QStringLiteral("[… %1 lines dropped …]").arg(lost);
        emitLine(l, true, true);
    }
    if (!batch.empty()) {
        file.flush();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastSignalMs >= 33) {
            lastSignalMs = now;
            emit q->linesChanged();
        } else if (!signalPending) {
            signalPending = true;
            QTimer::singleShot(int(33 - (now - lastSignalMs)), timer, [this] {
                signalPending = false;
                lastSignalMs = QDateTime::currentMSecsSinceEpoch();
                emit q->linesChanged();
            });
        }
    }
}

void Log::Impl::handle(const Slot &s, const QByteArray &utf8)
{
    const QString text = QString::fromUtf8(utf8);
    Line l;
    l.timeMs = s.timeMs;
    l.level = s.level;
    l.kind = s.kind;
    l.channel = s.channel;
    l.client = s.client;
    l.colour = s.colour;
    const bool fileCommands = q->m_options.fileCommands;
    if (s.record == 0) {
        l.text = text;
        emitLine(l, true, true);
        return;
    }
    if (s.record == 3) {
        const QStringList parts = text.split(QChar(0x1f));
        l.text = parts.value(0);
        emitLine(l, true, true);
        l.level = Level::Info;
        l.continuation = true;
        l.text = parts.value(1);
        emitLine(l, true, true);
        return;
    }
    if (s.record == 2) {
        if (!showBroadcasts)
            return;
        l.text = q->m_options.originalCommandFormat
                     ? QStringLiteral("%1:  command <0 %2>").arg(QLatin1String(channelPrefix(s.channel, Kind::Broadcast)), text)
                     : QStringLiteral("<~~ 0 %1  (%2 recipients)").arg(text).arg(s.client);
        l.client = 0;
        emitLine(l, fileCommands, true);
        return;
    }
    // record 1: a command event.
    const QStringList f = text.split(QChar(0x1f));
    TraceEntry t;
    t.timeMs = s.timeMs;
    t.channel = s.channel;
    t.client = s.client;
    t.id = f.value(0);
    const bool silent = f.value(1) == QLatin1String("1");
    t.error = f.value(2) == QLatin1String("1");
    t.durationUs = f.value(3).toLongLong();
    t.frame = f.value(4).toLongLong();
    t.origin = f.value(5);
    t.internal = s.kind == Kind::Internal;
    t.request = f.value(6);
    t.reply = f.value(7);
    {
        QMutexLocker lock(&traceMutex);
        trace.push_back(t);
        while (int(trace.size()) > std::max(1, q->m_options.traceSize))
            trace.pop_front();
    }
    putCrashTrace(QStringLiteral("%1 %2 #%3 %4 ---> %5 <--- %6")
                      .arg(QDateTime::fromMSecsSinceEpoch(t.timeMs).toString(QStringLiteral("HH:mm:ss.zzz")), QLatin1String(channelName(t.channel)))
                      .arg(t.client)
                      .arg(t.id, t.request, t.reply.left(200))
                      .toUtf8());
    const bool show = t.internal ? showInternal.load() : showCommands.load();
    if (!show && !fileCommands)
        return;
    const QString pfx = QLatin1String(channelPrefix(s.channel, s.kind));
    const QString who = t.internal ? t.origin : QStringLiteral("#%1").arg(t.client);
    QString replyFirst = t.reply;
    QString extra;
    if (const qsizetype nl = t.reply.indexOf(u'\n'); nl >= 0) {
        replyFirst = t.reply.left(nl);
        extra = QStringLiteral(" (+%1 lines, %2 B)").arg(t.reply.count(u'\n')).arg(t.reply.toUtf8().size());
    }
    if (q->m_options.originalCommandFormat) {
        l.text = QStringLiteral("%1: receive <%2 %3>").arg(pfx, t.id, t.request);
        emitLine(l, fileCommands, show);
        if (silent)
            l.text = QStringLiteral("%1:  answer (not sent) <<empty>>").arg(pfx);
        else if (s.channel == Channel::Binary)
            l.text = QStringLiteral("%1:  icon <%2>").arg(pfx, t.reply); // 6998: `GUI:  icon <<binary>>` (SC§1.4)
        else
            l.text = QStringLiteral("%1:  answer <%2 %3>%4").arg(pfx, t.id, replyFirst, extra);
        if (!extra.isEmpty())
            l.detail = t.reply;
        l.continuation = true;
        emitLine(l, fileCommands, show);
    } else {
        l.text = QStringLiteral("%1 %2 ---> %3 %4").arg(who, QLatin1String(channelName(s.channel)), t.id, t.request);
        emitLine(l, fileCommands, show);
        if (!silent) {
            l.text = QStringLiteral("%1 %2 <--- %3 %4%5  %6 µs%7")
                         .arg(who, QLatin1String(channelName(s.channel)), t.id, replyFirst, extra)
                         .arg(t.durationUs)
                         .arg(t.frame >= 0 ? QStringLiteral(" f%1").arg(t.frame) : QString());
            if (!extra.isEmpty())
                l.detail = t.reply;
            l.continuation = true;
            emitLine(l, fileCommands, show);
        }
    }
}

void Log::Impl::emitLine(Line line, bool toFile, bool toStoreAndStream)
{
    if (toStoreAndStream) {
        appendStore(line);
        writeStream(line);
        writeCopy(line);
        putCrashLine(formatLine(line).toUtf8());
        if (line.level >= Level::Error && line.level != Level::Command)
            emit q->errorLogged();
    }
    if (toFile)
        writeFile(line);
}

void Log::Impl::appendStore(const Line &line)
{
    QMutexLocker lock(&storeMutex);
    store.push_back(line);
    storeBytes += line.text.size() * 2 + 48;
    const int maxLines = std::max(100, q->m_options.scrollbackLines);
    while (int(store.size()) > maxLines || (storeBytes > q->m_options.scrollbackBytes && store.size() > 1)) {
        storeBytes -= store.front().text.size() * 2 + 48;
        store.pop_front();
        ++first;
    }
    ++revision;
}

void Log::Impl::writeStream(const Line &line)
{
    // SC§7: console format; commands only with Show Commands; ANSI colours on a
    // TTY; under systemd the priority prefix and no timestamp.
    if (line.level == Level::Command && !q->m_options.streamCommands && !showCommands)
        return;
    if (line.level < q->m_options.streamLevel && line.level != Level::Command)
        return;
    QByteArray out;
    if (journal) {
        int pri = 6;
        switch (line.level) {
        case Level::Trace:
        case Level::Debug:
            pri = 7;
            break;
        case Level::Warning:
            pri = 4;
            break;
        case Level::Error:
            pri = 3;
            break;
        case Level::Critical:
            pri = 2;
            break;
        default:
            pri = 6;
        }
        out = QByteArrayLiteral("<") + QByteArray::number(pri) + QByteArrayLiteral("> [") + QByteArray(1, levelLetter(displayLevel(line.level))) + QByteArrayLiteral("]: ")
            + line.text.toUtf8() + '\n';
    } else if (streamTty) {
        const char *colour = "\033[0m";
        switch (line.level) {
        case Level::Trace:
        case Level::Debug:
            colour = "\033[90m";
            break;
        case Level::Info:
            colour = "\033[32m";
            break;
        case Level::Warning:
            colour = "\033[93m";
            break;
        case Level::Error:
        case Level::Critical:
            colour = "\033[91m";
            break;
        case Level::Command:
            colour = displayLevel(line.level) == Level::Info ? "\033[32m" : "\033[36m";
            break;
        }
        const QString p = prefix(line.timeMs, displayLevel(line.level));
        out = QByteArray(colour) + p.left(p.size() - 2).toUtf8() + QByteArrayLiteral("\033[0m: ") + line.text.toUtf8() + '\n';
    } else {
        out = formatLine(line).toUtf8() + '\n';
    }
    [[maybe_unused]] const ssize_t n = ::write(2, out.constData(), size_t(out.size()));
}

void Log::Impl::writeFile(const Line &line)
{
    if (!file.isOpen())
        return;
    if (line.level < q->m_options.fileLevel && line.level != Level::Command)
        return;
    // OO§6.4: ISO-8601 UTC, level, category = kind, message.
    const QByteArray out = QDateTime::fromMSecsSinceEpoch(line.timeMs, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzzZ")).toLatin1() + ' '
                         + levelName(line.level) + ' ' + kindName(line.kind) + ": " + line.text.toUtf8() + '\n';
    file.write(out);
}

void Log::Impl::writeCopy(const Line &line)
{
    QMutexLocker lock(&copyMutex);
    if (copy.isOpen())
        copy.write(formatLine(line).toUtf8() + '\n');
}

} // namespace obc::console
