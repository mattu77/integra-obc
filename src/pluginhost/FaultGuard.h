// Crash containment for in-process plugins (specs/plugins/sdk/README.md SK§7.4.3):
// while a plugin callback runs, a thread-local frame names its module; a
// synchronous fault (SIGSEGV, SIGBUS, SIGFPE, SIGILL) inside it abandons the
// callback with a non-local return to the host's call site, quarantines the
// module and writes an async-signal-safe fault record. Faults outside plugin
// code go to the previous handler unchanged. On by default, also on air
// (QUESTIONS SK-Q3, answered); OBC_PLUGIN_FAULT_GUARD=0 turns it off.
// On 64-bit Windows the same with a vectored exception handler: the access
// violation, division by zero, illegal instruction or stack overflow goes to
// the handler first and it resumes the thread at a __builtin_longjmp to the
// call site (no OS unwinding through a broken plugin; the C runtime's longjmp
// would run one). A plugin's own __except for those codes never sees them.
#pragma once

#include "HostTypes.h"

#if defined(__unix__) || defined(__APPLE__)
#include <csetjmp>
#include <setjmp.h>
#define OBC_FAULT_GUARD_POSIX 1
#elif defined(_WIN64) && defined(__GNUC__) && defined(__x86_64__)
#define OBC_FAULT_GUARD_WIN 1
#endif

#include <atomic>

namespace obc::pluginhost {

struct GuardFrame {
#ifdef OBC_FAULT_GUARD_POSIX
    sigjmp_buf env;
#elif defined(OBC_FAULT_GUARD_WIN)
    void *env[5];
    bool stackOverflow = false;
#endif
    ModuleRecord *module = nullptr;
    const char *callback = nullptr;
    volatile int signal = 0;
    GuardFrame *prev = nullptr;
};

class FaultGuard
{
public:
    static bool enabled() { return s_enabled.load(std::memory_order_relaxed); }
    static void setEnabled(bool on);
    // The file fault records are appended to (opened once; the handler only writes).
    static void setRecordFile(const QString &path);
    static QString recordFile();

    // Runs `f` guarded; 0 when it returned normally, else the signal that ended it.
    template<typename F> static int run(ModuleRecord *module, const char *callback, F &&f)
    {
#ifdef OBC_FAULT_GUARD_POSIX
        if (!enabled() || !module) {
            f();
            return 0;
        }
        prepareThread();
        GuardFrame frame;
        frame.module = module;
        frame.callback = callback;
        frame.prev = t_frame;
        t_frame = &frame;
        if (sigsetjmp(frame.env, 0) == 0) {
            f();
            t_frame = frame.prev;
            return 0;
        }
        t_frame = frame.prev;
        return frame.signal;
#elif defined(OBC_FAULT_GUARD_WIN)
        if (!enabled() || !module) {
            f();
            return 0;
        }
        prepareThread();
        GuardFrame frame;
        frame.module = module;
        frame.callback = callback;
        frame.prev = t_frame;
        t_frame = &frame;
        if (__builtin_setjmp(frame.env) == 0) {
            f();
            t_frame = frame.prev;
            return 0;
        }
        t_frame = frame.prev;
        afterFault(frame);
        return frame.signal;
#else
        (void)module;
        (void)callback;
        f();
        return 0;
#endif
    }

    static thread_local GuardFrame *t_frame;

private:
    static void prepareThread();
    static void afterFault(const GuardFrame &frame);
    static std::atomic<bool> s_enabled;
};

} // namespace obc::pluginhost
