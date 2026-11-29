// Ray-traced reflections, an OBC extension (specs/render/v4/rt-reflections.md,
// cited RTR§n): which engine computes the reflections of a V4 scene's
// GLOBALS*SSR (the screen-space trace of R4P§2, or hardware ray queries), and
// the Vulkan device that can do the latter. QRhi enables no ray tracing
// features on the devices it creates, so when ray tracing is requested and the
// physical device offers it, the device is created here — as QRhi would,
// plus VK_KHR_acceleration_structure / VK_KHR_ray_query and what they need —
// and handed to QRhi (QRhiVulkanNativeHandles). In every other case QRhi
// creates its device exactly as before (RTR§2).
#pragma once

#include "ReflectionsEngine.h"

#include <QtGui/qtguiglobal.h>
#include <rhi/qrhi.h>

#include <memory>

class QVulkanInstance;

namespace obc::render {

// The device of `rhi` was created with the ray tracing features (false on
// OpenGL, on a device QRhi created itself, on a null rhi).
bool rtReflectionsEnabled(QRhi *rhi);

#if QT_CONFIG(vulkan)
// Before QVulkanInstance::create(): with ray tracing requested, at least
// Vulkan 1.1 (the extensions need it); nothing otherwise.
void prepareRtInstance(QVulkanInstance *inst);

// The physical device QRhi would choose on `inst` (Vulkan 1.1 or later) offers
// ray-traced reflections: rtReflectionsSupported() without a probe instance.
bool rtReflectionsSupported(QVulkanInstance *inst);

// QRhi::create(QRhi::Vulkan, …). With ray tracing requested and offered by the
// physical device QRhi would choose, the device is made here and imported;
// *keeper then owns it and must be released after the QRhi is destroyed (and
// before the instance). Otherwise the plain QRhi::create() and *keeper as it
// was (pass an empty one; a QRhi made with an earlier value must be gone).
QRhi *createVulkanRhi(QRhiVulkanInitParams *params, QRhi::Flags flags, std::shared_ptr<void> *keeper);
#endif

} // namespace obc::render
