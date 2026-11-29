#include "FaultGuard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef OBC_FAULT_GUARD_POSIX
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

#ifdef OBC_FAULT_GUARD_WIN
#include <windows.h>

#include <csignal>
#include <fcntl.h>
#include <io.h>
#include <malloc.h>
#endif

#include <cstdlib>
#include <cstring>
#include <mutex>

namespace obc::pluginhost {

thread_local GuardFrame *FaultGuard::t_frame = nullptr;
std::atomic<bool> FaultGuard::s_enabled{true};

namespace {

#if defined(OBC_FAULT_GUARD_POSIX) || defined(OBC_FAULT_GUARD_WIN)
std::atomic<int> s_fd{-1};
QString s_path;
std::once_flag s_installed;

// async-signal-safe helpers
size_t cstrlen(const char *s)
{
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

void put(char *buf, size_t &at, size_t cap, const char *s, size_t n)
{
    for (size_t i = 0; i < n && at < cap; ++i)
        buf[at++] = s[i];
}

void putInt(char *buf, size_t &at, size_t cap, int v)
{
    char tmp[16];
    size_t n = 0;
    unsigned u = v < 0 ? unsigned(-v) : unsigned(v);
    do {
        tmp[n++] = char('0' + u % 10);
        u /= 10;
    } while (u && n < sizeof tmp);
    if (v < 0)
        put(buf, at, cap, "-", 1);
    while (n)
        put(buf, at, cap, &tmp[--n], 1);
}

void writeRecord(const GuardFrame &f, int sig)
{
    const int fd = s_fd.load(std::memory_order_relaxed);
    if (fd < 0 || !f.module)
        return;
    char buf[1024];
    size_t at = 0;
    const QByteArray &prefix = f.module->faultPrefix;
    put(buf, at, sizeof buf, prefix.constData(), size_t(prefix.size()));
    put(buf, at, sizeof buf, ",\"callback\":\"", 13);
    put(buf, at, sizeof buf, f.callback, cstrlen(f.callback));
    put(buf, at, sizeof buf, "\",\"signal\":", 11);
    putInt(buf, at, sizeof buf, sig);
    put(buf, at, sizeof buf, "}\n", 2);
#ifdef OBC_FAULT_GUARD_WIN
    int r = ::_write(fd, buf, unsigned(at));
#else
    ssize_t r = ::write(fd, buf, at);
#endif
    (void)r;
}
#endif

#ifdef OBC_FAULT_GUARD_WIN
// The signal numbers of the fault records and of FaultGuard::run's result.
int signalOf(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_DATATYPE_MISALIGNMENT:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        return SIGSEGV;
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_INVALID_OPERATION:
    case EXCEPTION_FLT_OVERFLOW:
        return SIGFPE;
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
        return SIGILL;
    }
    return 0;
}

[[noreturn]] void resumeAtCallSite()
{
    __builtin_longjmp(FaultGuard::t_frame->env, 1);
}

LONG CALLBACK vectoredHandler(EXCEPTION_POINTERS *e)
{
    GuardFrame *f = FaultGuard::t_frame;
    const int sig = f && FaultGuard::enabled() ? signalOf(e->ExceptionRecord->ExceptionCode) : 0;
    if (!sig)
        return EXCEPTION_CONTINUE_SEARCH; // not plugin code, or a C++ exception and the like
    f->signal = sig;
    f->stackOverflow = e->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW;
    if (f->module)
        f->module->quarantined.store(true, std::memory_order_relaxed);
    writeRecord(*f, sig);
    // Leave the exception dispatcher normally, then jump: below the fault's
    // stack pointer, with the alignment of a function entry.
    CONTEXT *c = e->ContextRecord;
    c->Rsp = ((c->Rsp - 0x100) & ~DWORD64(15)) - 8;
    c->Rip = reinterpret_cast<DWORD64>(&resumeAtCallSite);
    return EXCEPTION_CONTINUE_EXECUTION;
}

thread_local bool t_stackGuarantee = false;
#endif

#ifdef OBC_FAULT_GUARD_POSIX
constexpr int Signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};
struct sigaction s_old[NSIG];

void handler(int sig, siginfo_t *, void *)
{
    GuardFrame *f = FaultGuard::t_frame;
    if (f && FaultGuard::enabled()) {
        f->signal = sig;
        if (f->module)
            f->module->quarantined.store(true, std::memory_order_relaxed);
        writeRecord(*f, sig);
        siglongjmp(f->env, 1);
    }
    // Not plugin code: the previous handler (or the default action) takes it.
    sigaction(sig, &s_old[sig], nullptr);
}

void install()
{
    struct sigaction sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = &handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int s : Signals)
        sigaction(s, &sa, &s_old[s]);
}

struct AltStack {
    void *mem = nullptr;
    bool prepared = false;
    ~AltStack()
    {
        if (!mem)
            return;
        stack_t off;
        std::memset(&off, 0, sizeof off);
        off.ss_flags = SS_DISABLE;
        sigaltstack(&off, nullptr);
        std::free(mem);
    }
};
thread_local AltStack t_altStack;
#endif

} // namespace

void FaultGuard::prepareThread()
{
#ifdef OBC_FAULT_GUARD_POSIX
    std::call_once(s_installed, install);
    if (t_altStack.prepared)
        return;
    t_altStack.prepared = true;
    // A stack overflow in plugin code must still reach the handler.
    stack_t cur;
    if (sigaltstack(nullptr, &cur) == 0 && !(cur.ss_flags & SS_DISABLE))
        return; // the thread has its own already
    const size_t size = 64 * 1024;
    t_altStack.mem = std::malloc(size);
    stack_t ss;
    std::memset(&ss, 0, sizeof ss);
    ss.ss_sp = t_altStack.mem;
    ss.ss_size = size;
    sigaltstack(&ss, nullptr);
#elif defined(OBC_FAULT_GUARD_WIN)
    std::call_once(s_installed, [] { AddVectoredExceptionHandler(1, vectoredHandler); });
    if (t_stackGuarantee)
        return;
    t_stackGuarantee = true;
    // A stack overflow in plugin code must still leave room for the handler.
    ULONG size = 64 * 1024;
    SetThreadStackGuarantee(&size);
#endif
}

void FaultGuard::afterFault(const GuardFrame &frame)
{
#ifdef OBC_FAULT_GUARD_WIN
    if (frame.stackOverflow)
        _resetstkoflw(); // puts the guard page back
#else
    (void)frame;
#endif
}

void FaultGuard::setEnabled(bool on)
{
    s_enabled.store(on, std::memory_order_relaxed);
}

void FaultGuard::setRecordFile(const QString &path)
{
#ifdef OBC_FAULT_GUARD_POSIX
    if (path == s_path && s_fd.load() >= 0)
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    const int old = s_fd.exchange(fd);
    if (old >= 0)
        ::close(old);
    s_path = path;
#elif defined(OBC_FAULT_GUARD_WIN)
    if (path == s_path && s_fd.load() >= 0)
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    const int fd = ::_wopen(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
                            _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
    const int old = s_fd.exchange(fd);
    if (old >= 0)
        ::_close(old);
    s_path = path;
#else
    (void)path;
#endif
}

QString FaultGuard::recordFile()
{
#if defined(OBC_FAULT_GUARD_POSIX) || defined(OBC_FAULT_GUARD_WIN)
    return s_path;
#else
    return {};
#endif
}

} // namespace obc::pluginhost
