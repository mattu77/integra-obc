#include "Memory.h"

#include "Interpreter.h"

#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace obc::native {

void preferLocalMemory()
{
#if defined(__linux__) && defined(SYS_set_mempolicy)
    static bool done = false;
    if (done)
        return;
    done = true;
    constexpr int MpolLocal = 4; // MPOL_LOCAL (uapi/linux/mempolicy.h)
    if (syscall(SYS_set_mempolicy, MpolLocal, nullptr, 0) != 0)
        qCDebug(lcNative) << "set_mempolicy(MPOL_LOCAL) not available";
#endif
}

} // namespace obc::native
