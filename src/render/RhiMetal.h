// QRhi's Metal backend: the native GPU path on macOS, where Qt has no Vulkan.
// Elsewhere createMetalRhi() answers null and metalNative() is false, so the
// callers keep their Vulkan → OpenGL order.
#pragma once

#include <rhi/qrhi.h>

namespace obc::render {

constexpr bool metalNative()
{
#ifdef Q_OS_MACOS
    return true;
#else
    return false;
#endif
}

inline QRhi *createMetalRhi(QRhi::Flags flags = {})
{
#ifdef Q_OS_MACOS
    QRhiMetalInitParams params;
    return QRhi::create(QRhi::Metal, &params, flags);
#else
    Q_UNUSED(flags);
    return nullptr;
#endif
}

} // namespace obc::render
