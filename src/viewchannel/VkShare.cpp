#include "VkShare.h"

#include "ViewProtocol.h"

#include <rhi/qrhi.h>
#if QT_CONFIG(vulkan)
#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>
#endif

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#ifdef Q_OS_WIN
#include <windows.h>
#if QT_CONFIG(vulkan)
#include <vulkan/vulkan_win32.h>
#endif
#else
#include <sys/mman.h>
#ifdef __linux__
#include <sys/sysmacros.h>
#else
#include <QRandomGenerator>
#include <sys/stat.h>
#include <sys/types.h>
#endif
#endif

namespace obc::viewchannel {

int createMemfd(const char *name, quint64 size, void **map)
{
#ifdef Q_OS_WIN
    // SV§4 on Windows: a pagefile-backed mapping; the handle takes the descriptor's place.
    Q_UNUSED(name)
    HANDLE h = ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(size >> 32), DWORD(size), nullptr);
    if (!h)
        return -1;
    if (map) {
        *map = ::MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, size_t(size));
        if (!*map) {
            ::CloseHandle(h);
            return -1;
        }
    }
    return int(quintptr(h));
#else
#ifdef __linux__
    const int fd = ::memfd_create(name, MFD_CLOEXEC | MFD_ALLOW_SEALING);
#else
    // No memfd (macOS): a POSIX shared memory object, unlinked at once so only
    // the descriptor (and its copies passed over the socket) keeps it.
    Q_UNUSED(name)
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        const QByteArray shmName = "/obc-" + QByteArray::number(::getpid(), 36) + '-'
                                   + QByteArray::number(QRandomGenerator::global()->generate64(), 36).left(16);
        fd = ::shm_open(shmName.constData(), O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0)
            ::shm_unlink(shmName.constData());
        else if (errno != EEXIST)
            break;
    }
    if (fd >= 0)
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
    if (fd < 0)
        return -1;
    if (::ftruncate(fd, off_t(size)) != 0) {
        ::close(fd);
        return -1;
    }
#ifdef __linux__
    ::fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);
#endif
    if (map) {
        void *p = ::mmap(nullptr, size_t(size), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) {
            ::close(fd);
            return -1;
        }
        *map = p;
    }
    return fd;
#endif
}

#if QT_CONFIG(vulkan)

void prepareInstance(QVulkanInstance *inst)
{
    // Vulkan 1.1 for the UUIDs, the DRM properties and the format modifiers (SV§3.3).
    inst->setApiVersion(QVersionNumber(1, 1));
}

QByteArrayList shareDeviceExtensions()
{
#ifdef Q_OS_WIN
    return {QByteArrayLiteral("VK_KHR_external_memory_win32")};
#endif
    return {QByteArrayLiteral("VK_KHR_external_memory_fd"), QByteArrayLiteral("VK_EXT_external_memory_dma_buf"),
            QByteArrayLiteral("VK_EXT_image_drm_format_modifier"), QByteArrayLiteral("VK_EXT_external_memory_host"),
            QByteArrayLiteral("VK_EXT_physical_device_drm")};
}

bool VkContext::init(QRhi *rhi)
{
    if (!rhi || rhi->backend() != QRhi::Vulkan)
        return false;
    const auto *h = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    if (!h || !h->inst || !h->dev)
        return false;
    inst = h->inst;
    phys = h->physDev;
    dev = h->dev;
    gfxFamily = h->gfxQueueFamilyIdx;
    df = inst->deviceFunctions(dev);
    f = inst->functions();
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(inst->getInstanceProcAddr("vkGetDeviceProcAddr"));
    if (!gdpa)
        return false;
    // Core 1.1 (an instance made for 1.1+), else the KHR names of an instance with
    // VK_KHR_get_physical_device_properties2.
    getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(inst->getInstanceProcAddr("vkGetPhysicalDeviceProperties2"));
    if (!getProperties2)
        getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(inst->getInstanceProcAddr("vkGetPhysicalDeviceProperties2KHR"));
    getFormatProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(inst->getInstanceProcAddr("vkGetPhysicalDeviceFormatProperties2"));
    if (!getFormatProperties2)
        getFormatProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(inst->getInstanceProcAddr("vkGetPhysicalDeviceFormatProperties2KHR"));
    // Which of the extensions the device has (QRhi enables the requested ones it supports).
    uint32_t n = 0;
    f->vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, nullptr);
    QList<VkExtensionProperties> exts(n);
    f->vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, exts.data());
    auto has = [&](const char *name) {
        for (const VkExtensionProperties &e : exts)
            if (std::strcmp(e.extensionName, name) == 0)
                return true;
        return false;
    };
#ifdef Q_OS_WIN
    opaqueFd = has("VK_KHR_external_memory_win32");
#else
    opaqueFd = has("VK_KHR_external_memory_fd");
#endif
    dmaBuf = opaqueFd && has("VK_EXT_external_memory_dma_buf") && has("VK_EXT_image_drm_format_modifier");
    modifiers = has("VK_EXT_image_drm_format_modifier");
    hostMemory = has("VK_EXT_external_memory_host");
    drmProps = has("VK_EXT_physical_device_drm");
#ifdef Q_OS_WIN
    getMemoryWin32Handle = opaqueFd ? gdpa(dev, "vkGetMemoryWin32HandleKHR") : nullptr;
    opaqueFd = opaqueFd && getMemoryWin32Handle;
#else
    if (opaqueFd) {
        getMemoryFd = reinterpret_cast<PFN_vkGetMemoryFdKHR>(gdpa(dev, "vkGetMemoryFdKHR"));
        getMemoryFdProperties = reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(gdpa(dev, "vkGetMemoryFdPropertiesKHR"));
    }
    if (modifiers)
        getImageModifier = reinterpret_cast<PFN_vkGetImageDrmFormatModifierPropertiesEXT>(gdpa(dev, "vkGetImageDrmFormatModifierPropertiesEXT"));
    if (hostMemory)
        getHostPointerProperties = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(gdpa(dev, "vkGetMemoryHostPointerPropertiesEXT"));
    opaqueFd = opaqueFd && getMemoryFd;
#endif
    dmaBuf = dmaBuf && getMemoryFd && getMemoryFdProperties && getImageModifier;
    hostMemory = hostMemory && getHostPointerProperties;
    f->vkGetPhysicalDeviceMemoryProperties(phys, &memory);
    if (getProperties2) {
        VkPhysicalDeviceIDProperties id{};
        id.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
        VkPhysicalDeviceExternalMemoryHostPropertiesEXT host{};
        host.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
        VkPhysicalDeviceDrmPropertiesEXT drm{};
        drm.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT;
        id.pNext = hostMemory ? static_cast<void *>(&host) : nullptr;
        if (drmProps) {
            if (hostMemory)
                host.pNext = &drm;
            else
                id.pNext = &drm;
        }
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &id;
        getProperties2(phys, &p2);
        std::memcpy(deviceUuid.data(), id.deviceUUID, 16);
        std::memcpy(driverUuid.data(), id.driverUUID, 16);
        if (hostMemory && host.minImportedHostPointerAlignment)
            hostPointerAlignment = host.minImportedHostPointerAlignment;
#ifndef Q_OS_WIN
        if (drmProps && drm.hasRender)
            drmRenderDev = quint64(makedev(unsigned(drm.renderMajor), unsigned(drm.renderMinor)));
#endif
    }
    return true;
}

QList<quint64> VkContext::supportedModifiers(VkFormatFeatureFlags features) const
{
    QList<quint64> out;
    if (!modifiers || !getFormatProperties2)
        return out;
    VkDrmFormatModifierPropertiesListEXT list{};
    list.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT;
    VkFormatProperties2 fp{};
    fp.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    fp.pNext = &list;
    getFormatProperties2(phys, VK_FORMAT_R8G8B8A8_UNORM, &fp);
    QList<VkDrmFormatModifierPropertiesEXT> props(list.drmFormatModifierCount);
    list.pDrmFormatModifierProperties = props.data();
    getFormatProperties2(phys, VK_FORMAT_R8G8B8A8_UNORM, &fp);
    for (const VkDrmFormatModifierPropertiesEXT &p : props)
        if (p.drmFormatModifierPlaneCount == 1 && (p.drmFormatModifierTilingFeatures & features) == features)
            out << p.drmFormatModifier;
    return out;
}

int VkContext::memoryType(quint32 bits, VkMemoryPropertyFlags want) const
{
    for (quint32 i = 0; i < memory.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want)
            return int(i);
    for (quint32 i = 0; i < memory.memoryTypeCount; ++i)
        if (bits & (1u << i))
            return int(i);
    return -1;
}

void SharedImage::destroy(const VkContext &c)
{
    if (image)
        c.df->vkDestroyImage(c.dev, image, nullptr);
    if (memory)
        c.df->vkFreeMemory(c.dev, memory, nullptr);
    image = VK_NULL_HANDLE;
    memory = VK_NULL_HANDLE;
}

VkImageUsageFlags sharedImageUsage()
{
    return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
}

static VkExternalMemoryHandleTypeFlagBits handleBits(Handle h)
{
#ifdef Q_OS_WIN
    Q_UNUSED(h)
    return VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
    return h == Handle::OpaqueFd ? VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT : VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
#endif
}

static VkResult allocDedicated(const VkContext &c, VkImage image, quint32 typeBits, const void *importOrExport, VkDeviceMemory *mem,
                               quint64 *size)
{
    VkMemoryRequirements req{};
    c.df->vkGetImageMemoryRequirements(c.dev, image, &req);
    const int type = c.memoryType(req.memoryTypeBits & (typeBits ? typeBits : ~0u), VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type < 0)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkMemoryDedicatedAllocateInfo ded{};
    ded.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    ded.pNext = importOrExport;
    ded.image = image;
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &ded;
    ai.allocationSize = *size ? std::max<VkDeviceSize>(*size, req.size) : req.size;
    ai.memoryTypeIndex = quint32(type);
    *size = ai.allocationSize;
    return c.df->vkAllocateMemory(c.dev, &ai, nullptr, mem);
}

bool createExportImage(const VkContext &c, quint32 w, quint32 h, Handle handle, const QList<quint64> &modifiers, SharedImage *out, int *fd,
                       QString *error)
{
    *out = SharedImage{};
    *fd = -1;
    VkExternalMemoryImageCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext.handleTypes = handleBits(handle);
    VkImageDrmFormatModifierListCreateInfoEXT modList{};
    modList.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT;
    QList<quint64> mods = modifiers;
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.pNext = &ext;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = sharedImageUsage();
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (handle == Handle::DmaBuf) {
        if (mods.isEmpty()) {
            if (error)
                *error = QStringLiteral("no common DRM format modifier");
            return false;
        }
        modList.drmFormatModifierCount = quint32(mods.size());
        modList.pDrmFormatModifiers = reinterpret_cast<const uint64_t *>(mods.constData());
        ext.pNext = &modList;
        ci.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    }
    if (VkResult r = c.df->vkCreateImage(c.dev, &ci, nullptr, &out->image); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkCreateImage (export) failed: %1").arg(int(r));
        return false;
    }
    VkExportMemoryAllocateInfo exp{};
    exp.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
    exp.handleTypes = handleBits(handle);
    quint64 size = 0;
    if (VkResult r = allocDedicated(c, out->image, 0, &exp, &out->memory, &size); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkAllocateMemory (export) failed: %1").arg(int(r));
        out->destroy(c);
        return false;
    }
    out->size = size;
    c.df->vkBindImageMemory(c.dev, out->image, out->memory, 0);
    if (handle == Handle::DmaBuf) {
        VkImageDrmFormatModifierPropertiesEXT mp{};
        mp.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT;
        c.getImageModifier(c.dev, out->image, &mp);
        out->modifier = mp.drmFormatModifier;
        VkImageSubresource sub{};
        sub.aspectMask = VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT;
        VkSubresourceLayout layout{};
        c.df->vkGetImageSubresourceLayout(c.dev, out->image, &sub, &layout);
        out->offset = quint32(layout.offset);
        out->rowPitch = quint32(layout.rowPitch);
    }
#ifdef Q_OS_WIN
    VkMemoryGetWin32HandleInfoKHR wi{};
    wi.sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
    wi.memory = out->memory;
    wi.handleType = handleBits(handle);
    HANDLE nt = nullptr;
    if (VkResult r = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(c.getMemoryWin32Handle)(c.dev, &wi, &nt); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkGetMemoryWin32HandleKHR failed: %1").arg(int(r));
        out->destroy(c);
        return false;
    }
    *fd = int(quintptr(nt));
#else
    VkMemoryGetFdInfoKHR gi{};
    gi.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
    gi.memory = out->memory;
    gi.handleType = handleBits(handle);
    if (VkResult r = c.getMemoryFd(c.dev, &gi, fd); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkGetMemoryFdKHR failed: %1").arg(int(r));
        out->destroy(c);
        *fd = -1;
        return false;
    }
#endif
    return true;
}

bool importImage(const VkContext &c, quint32 w, quint32 h, Handle handle, int fd, quint64 size, quint64 modifier, quint32 offset,
                 quint32 rowPitch, SharedImage *out, QString *error)
{
    *out = SharedImage{};
    VkExternalMemoryImageCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext.handleTypes = handleBits(handle);
    VkSubresourceLayout plane{};
    plane.offset = offset;
    plane.rowPitch = rowPitch;
    VkImageDrmFormatModifierExplicitCreateInfoEXT explicitMod{};
    explicitMod.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
    explicitMod.drmFormatModifier = modifier;
    explicitMod.drmFormatModifierPlaneCount = 1;
    explicitMod.pPlaneLayouts = &plane;
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.pNext = &ext;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = sharedImageUsage();
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (handle == Handle::DmaBuf) {
        ext.pNext = &explicitMod;
        ci.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    }
    if (VkResult r = c.df->vkCreateImage(c.dev, &ci, nullptr, &out->image); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkCreateImage (import) failed: %1").arg(int(r));
        return false;
    }
    quint32 typeBits = 0;
    if (handle == Handle::DmaBuf) {
        VkMemoryFdPropertiesKHR fp{};
        fp.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR;
        if (c.getMemoryFdProperties(c.dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fp) == VK_SUCCESS)
            typeBits = fp.memoryTypeBits;
    }
#ifdef Q_OS_WIN
    VkImportMemoryWin32HandleInfoKHR imp{};
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
    imp.handleType = handleBits(handle);
    imp.handle = reinterpret_cast<HANDLE>(quintptr(fd));
#else
    VkImportMemoryFdInfoKHR imp{};
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    imp.handleType = handleBits(handle);
    imp.fd = fd;
#endif
    quint64 allocSize = size;
    if (VkResult r = allocDedicated(c, out->image, typeBits, &imp, &out->memory, &allocSize); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkAllocateMemory (import) failed: %1").arg(int(r));
        out->destroy(c);
        return false;
    }
    out->size = allocSize;
    out->modifier = modifier;
    if (VkResult r = c.df->vkBindImageMemory(c.dev, out->image, out->memory, 0); r != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkBindImageMemory (import) failed: %1").arg(int(r));
        out->destroy(c);
        return false;
    }
#ifdef Q_OS_WIN
    closeShared(fd); // an NT handle stays the importer's; the caller's contract is that of an fd
#endif
    return true;
}

void HostBuffer::destroy(const VkContext &c)
{
    if (buffer)
        c.df->vkDestroyBuffer(c.dev, buffer, nullptr);
    if (memory)
        c.df->vkFreeMemory(c.dev, memory, nullptr);
    buffer = VK_NULL_HANDLE;
    memory = VK_NULL_HANDLE;
}

bool importHostPointer(const VkContext &c, void *ptr, quint64 size, VkBufferUsageFlags usage, HostBuffer *out, QString *error)
{
    *out = HostBuffer{};
    if (!c.hostMemory) {
        if (error)
            *error = QStringLiteral("VK_EXT_external_memory_host not available");
        return false;
    }
    if (quintptr(ptr) % c.hostPointerAlignment || size % c.hostPointerAlignment) {
        if (error)
            *error = QStringLiteral("host pointer not aligned to %1").arg(c.hostPointerAlignment);
        return false;
    }
    VkMemoryHostPointerPropertiesEXT hp{};
    hp.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT;
    if (c.getHostPointerProperties(c.dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, ptr, &hp) != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkGetMemoryHostPointerPropertiesEXT failed");
        return false;
    }
    VkExternalMemoryBufferCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO;
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.pNext = &ext;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (c.df->vkCreateBuffer(c.dev, &bi, nullptr, &out->buffer) != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkCreateBuffer (host) failed");
        return false;
    }
    VkMemoryRequirements req{};
    c.df->vkGetBufferMemoryRequirements(c.dev, out->buffer, &req);
    const int type = c.memoryType(req.memoryTypeBits & hp.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    VkImportMemoryHostPointerInfoEXT imp{};
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT;
    imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    imp.pHostPointer = ptr;
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &imp;
    ai.allocationSize = size;
    ai.memoryTypeIndex = quint32(std::max(type, 0));
    if (type < 0 || c.df->vkAllocateMemory(c.dev, &ai, nullptr, &out->memory) != VK_SUCCESS) {
        if (error)
            *error = QStringLiteral("vkAllocateMemory (host pointer) failed");
        out->destroy(c);
        return false;
    }
    c.df->vkBindBufferMemory(c.dev, out->buffer, out->memory, 0);
    return true;
}

void imageBarrier(const VkContext &c, VkCommandBuffer cb, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout, quint32 srcFamily,
                  quint32 dstFamily, VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                  VkPipelineStageFlags dstStage)
{
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = srcFamily;
    b.dstQueueFamilyIndex = dstFamily;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    c.df->vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

#endif

} // namespace obc::viewchannel
