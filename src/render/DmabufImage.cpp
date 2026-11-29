#include "DmabufImage.h"

#include <QtGui/qtguiglobal.h>
#include <rhi/qrhi.h>

#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)
#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>
#include <QVulkanInstance>

#include <unistd.h>
#endif

namespace obc::render {

#if QT_CONFIG(vulkan) && defined(Q_OS_LINUX)

namespace {

const QRhiVulkanNativeHandles *handles(QRhi *rhi)
{
    if (!rhi || rhi->backend() != QRhi::Vulkan)
        return nullptr;
    const auto *h = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    return h && h->inst && h->dev && h->physDev ? h : nullptr;
}

} // namespace

QList<QByteArray> dmabufImportDeviceExtensions()
{
    return {QByteArrayLiteral("VK_KHR_external_memory_fd"), QByteArrayLiteral("VK_EXT_external_memory_dma_buf"),
            QByteArrayLiteral("VK_EXT_image_drm_format_modifier"), QByteArrayLiteral("VK_KHR_image_format_list")};
}

QList<quint64> dmabufRenderModifiers(QRhi *rhi)
{
    QList<quint64> out;
    const QRhiVulkanNativeHandles *h = handles(rhi);
    if (!h)
        return out;
    // The entry point exists only on a device made with the extension.
    if (!h->inst->getInstanceProcAddr("vkGetPhysicalDeviceFormatProperties2")
        || !h->inst->deviceFunctions(h->dev) || !h->inst->functions()->vkGetDeviceProcAddr(h->dev, "vkGetMemoryFdPropertiesKHR"))
        return out;
    auto props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(h->inst->getInstanceProcAddr("vkGetPhysicalDeviceFormatProperties2"));
    VkDrmFormatModifierPropertiesListEXT list{};
    list.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT;
    VkFormatProperties2 fp{};
    fp.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    fp.pNext = &list;
    props2(h->physDev, VK_FORMAT_B8G8R8A8_UNORM, &fp);
    std::vector<VkDrmFormatModifierPropertiesEXT> mods(list.drmFormatModifierCount);
    list.pDrmFormatModifierProperties = mods.data();
    props2(h->physDev, VK_FORMAT_B8G8R8A8_UNORM, &fp);
    for (uint32_t i = 0; i < list.drmFormatModifierCount; ++i)
        if (mods[i].drmFormatModifierPlaneCount == 1 && (mods[i].drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
            out.append(mods[i].drmFormatModifier);
    return out;
}

bool importDmabufImage(QRhi *rhi, int fd, QSize size, quint64 modifier, quint32 rowPitch, quint32 offset, DmabufImage *out, QString *error)
{
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    const QRhiVulkanNativeHandles *h = handles(rhi);
    if (!h)
        return fail(QStringLiteral("not a Vulkan renderer"));
    QVulkanFunctions *f = h->inst->functions();
    QVulkanDeviceFunctions *df = h->inst->deviceFunctions(h->dev);
    auto fdProps = reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(f->vkGetDeviceProcAddr(h->dev, "vkGetMemoryFdPropertiesKHR"));
    if (!fdProps)
        return fail(QStringLiteral("the Vulkan device has no dma-buf import"));
    VkSubresourceLayout plane{};
    plane.offset = offset;
    plane.rowPitch = rowPitch;
    VkImageDrmFormatModifierExplicitCreateInfoEXT mod{};
    mod.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
    mod.drmFormatModifier = modifier;
    mod.drmFormatModifierPlaneCount = 1;
    mod.pPlaneLayouts = &plane;
    VkExternalMemoryImageCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext.pNext = &mod;
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.pNext = &ext;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_B8G8R8A8_UNORM;
    ii.extent = {uint32_t(size.width()), uint32_t(size.height()), 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    // What QRhi asks of a render-target texture it wraps.
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage image = VK_NULL_HANDLE;
    if (df->vkCreateImage(h->dev, &ii, nullptr, &image) != VK_SUCCESS)
        return fail(QStringLiteral("the scan-out image cannot be made in Vulkan"));
    VkMemoryRequirements req{};
    df->vkGetImageMemoryRequirements(h->dev, image, &req);
    VkMemoryFdPropertiesKHR props{};
    props.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR;
    if (fdProps(h->dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &props) != VK_SUCCESS) {
        df->vkDestroyImage(h->dev, image, nullptr);
        return fail(QStringLiteral("Vulkan cannot read the scan-out buffer's memory"));
    }
    VkPhysicalDeviceMemoryProperties mem{};
    f->vkGetPhysicalDeviceMemoryProperties(h->physDev, &mem);
    int type = -1;
    for (uint32_t i = 0; i < mem.memoryTypeCount && type < 0; ++i)
        if (req.memoryTypeBits & props.memoryTypeBits & (1u << i))
            type = int(i);
    const int own = type >= 0 ? ::dup(fd) : -1; // a successful import takes the descriptor over
    if (own < 0) {
        df->vkDestroyImage(h->dev, image, nullptr);
        return fail(QStringLiteral("no Vulkan memory type for the scan-out buffer"));
    }
    VkImportMemoryFdInfoKHR imp{};
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    imp.fd = own;
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &imp;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = uint32_t(type);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (df->vkAllocateMemory(h->dev, &ai, nullptr, &memory) != VK_SUCCESS) {
        ::close(own);
        df->vkDestroyImage(h->dev, image, nullptr);
        return fail(QStringLiteral("the scan-out buffer cannot be imported into Vulkan"));
    }
    if (df->vkBindImageMemory(h->dev, image, memory, 0) != VK_SUCCESS) {
        df->vkFreeMemory(h->dev, memory, nullptr);
        df->vkDestroyImage(h->dev, image, nullptr);
        return fail(QStringLiteral("the scan-out buffer cannot be bound in Vulkan"));
    }
    out->image = quint64(image);
    out->memory = quint64(memory);
    return true;
}

void destroyDmabufImage(QRhi *rhi, DmabufImage *image)
{
    const QRhiVulkanNativeHandles *h = handles(rhi);
    if (h && image->valid()) {
        QVulkanDeviceFunctions *df = h->inst->deviceFunctions(h->dev);
        df->vkDestroyImage(h->dev, VkImage(image->image), nullptr);
        df->vkFreeMemory(h->dev, VkDeviceMemory(image->memory), nullptr);
    }
    *image = {};
}

#else

QList<QByteArray> dmabufImportDeviceExtensions() { return {}; }
QList<quint64> dmabufRenderModifiers(QRhi *) { return {}; }
bool importDmabufImage(QRhi *, int, QSize, quint64, quint32, quint32, DmabufImage *, QString *error)
{
    if (error)
        *error = QStringLiteral("dma-buf import is not available in this build");
    return false;
}
void destroyDmabufImage(QRhi *, DmabufImage *image) { *image = {}; }

#endif

} // namespace obc::render
