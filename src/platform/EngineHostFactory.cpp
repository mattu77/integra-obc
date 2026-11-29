#include "EngineHost.h"

#if defined(Q_OS_LINUX)
#include "linux/LinuxEngineHost.h"
#endif

namespace obc {

std::unique_ptr<EngineHost> EngineHost::create(QObject *parent)
{
#if defined(Q_OS_LINUX)
    return std::make_unique<LinuxEngineHost>(parent);
#else
    // Windows: plain native QWidget whose winId() is the HWND (later milestone).
    // macOS: needs the phase-2 native renderer.
    Q_UNUSED(parent);
    return nullptr;
#endif
}

} // namespace obc
