// Vulkan helpers of the view channel's frame sharing (SV§4; on Windows `OpaqueFd`
// is an opaque NT handle, VK_KHR_external_memory_win32):
// exportable images (opaque fd, dmabuf with DRM format modifiers), their
// import on the other side, host-pointer buffers over a memfd (shm with
// VK_EXT_external_memory_host), and the barriers of the queue-family
// ownership transfer to / from VK_QUEUE_FAMILY_EXTERNAL. Both processes
// use these on the VkDevice of their QRhi (QRhi::nativeHandles()).
#pragma once

#include <QList>
#include <QString>
#include <QtGui/qtguiglobal.h>

#if QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif

#include <array>

class QRhi;

namespace obc::viewchannel {

#if QT_CONFIG(vulkan)

// Before QVulkanInstance::create(): the API version the sharing needs (1.1).
void prepareInstance(QVulkanInstance *inst);
// The device extensions both sides ask QRhi for (SV§4.1, §4.2, §4.3).
QByteArrayList shareDeviceExtensions();

struct VkContext {
    QVulkanInstance *inst = nullptr;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    quint32 gfxFamily = 0;
    QVulkanDeviceFunctions *df = nullptr;
    QVulkanFunctions *f = nullptr;
    PFN_vkVoidFunction getMemoryWin32Handle = nullptr; // Windows: vkGetMemoryWin32HandleKHR
    PFN_vkGetMemoryFdKHR getMemoryFd = nullptr;
    PFN_vkGetMemoryFdPropertiesKHR getMemoryFdProperties = nullptr;
    PFN_vkGetMemoryHostPointerPropertiesEXT getHostPointerProperties = nullptr;
    PFN_vkGetImageDrmFormatModifierPropertiesEXT getImageModifier = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 getProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties2 getFormatProperties2 = nullptr;
    bool opaqueFd = false, dmaBuf = false, modifiers = false, hostMemory = false, drmProps = false;
    std::array<quint8, 16> deviceUuid{}, driverUuid{};
    quint64 drmRenderDev = 0;
    quint64 hostPointerAlignment = 4096;
    VkPhysicalDeviceMemoryProperties memory{};

    bool init(QRhi *rhi);
    // DRM format modifiers usable for R8G8B8A8_UNORM with `features` (LINEAR included).
    QList<quint64> supportedModifiers(VkFormatFeatureFlags features) const;
    int memoryType(quint32 bits, VkMemoryPropertyFlags want) const;
};

enum class Handle { OpaqueFd, DmaBuf };

struct SharedImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    quint64 size = 0;
    quint64 modifier = 0;
    quint32 offset = 0, rowPitch = 0;
    quint32 memoryTypeBits = 0;
    void destroy(const VkContext &c);
};

// The VkImageCreateInfo usage of a shared view buffer (SV§4.1).
VkImageUsageFlags sharedImageUsage();

// Renderer: an exportable image of `w` × `h` (R8G8B8A8_UNORM); `fd` gets the
// exported memory fd (opaque) or plane-0 dmabuf fd. For DmaBuf the modifier
// is picked from `modifiers` (in that order).
bool createExportImage(const VkContext &c, quint32 w, quint32 h, Handle handle, const QList<quint64> &modifiers, SharedImage *out, int *fd,
                       QString *error);
// Editor: the same image over an imported fd (ownership of `fd` passes to Vulkan on success).
bool importImage(const VkContext &c, quint32 w, quint32 h, Handle handle, int fd, quint64 size, quint64 modifier, quint32 offset,
                 quint32 rowPitch, SharedImage *out, QString *error);

// shm (SV§4.3): a VkBuffer over host memory (a mapped memfd), or none when the
// extension is missing / the pointer is not aligned.
struct HostBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void destroy(const VkContext &c);
};
bool importHostPointer(const VkContext &c, void *ptr, quint64 size, VkBufferUsageFlags usage, HostBuffer *out, QString *error);

// One image barrier.
void imageBarrier(const VkContext &c, VkCommandBuffer cb, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                  quint32 srcFamily, quint32 dstFamily, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                  VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage);

#endif

// A sealed memfd of `size` bytes, mapped read/write; -1 on failure.
int createMemfd(const char *name, quint64 size, void **map);

} // namespace obc::viewchannel
