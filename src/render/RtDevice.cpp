#include "RtDevice.h"

#include <QByteArrayList>
#include <QMutex>
#include <QSet>

#include <atomic>
#include <cstring>
#include <mutex>
#include <optional>

#if QT_CONFIG(vulkan)
#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#endif

namespace obc::render {

namespace {
std::atomic<int> s_requested{int(ReflectionsEngine::Ssr)};
}

bool parseReflectionsEngine(const QString &text, ReflectionsEngine *engine)
{
    const QString t = text.trimmed().toLower();
    if (t == QLatin1String("ssr")) {
        *engine = ReflectionsEngine::Ssr;
        return true;
    }
    if (t == QLatin1String("raytraced") || t == QLatin1String("rt")) {
        *engine = ReflectionsEngine::RayTraced;
        return true;
    }
    return false;
}

QString reflectionsEngineName(ReflectionsEngine engine)
{
    return engine == ReflectionsEngine::RayTraced ? QStringLiteral("raytraced") : QStringLiteral("ssr");
}

ReflectionsEngine requestedReflections()
{
    if (!qEnvironmentVariableIsEmpty("OBC_REFLECTIONS")) {
        ReflectionsEngine e;
        if (parseReflectionsEngine(qEnvironmentVariable("OBC_REFLECTIONS"), &e))
            return e;
        static std::once_flag warned;
        std::call_once(warned, [] { qWarning("obcrender: OBC_REFLECTIONS is neither ssr nor raytraced; ignored"); });
    }
    return ReflectionsEngine(s_requested.load());
}

void setRequestedReflections(ReflectionsEngine engine) { s_requested.store(int(engine)); }

#if QT_CONFIG(vulkan)

namespace {

QMutex s_devicesMutex;
QSet<quintptr> s_rtDevices; // VkDevice handles created here with the ray tracing features

const char *const kRtExtensions[] = {"VK_KHR_deferred_host_operations", "VK_KHR_acceleration_structure", "VK_KHR_ray_query"};
// Core since Vulkan 1.2; extensions of a 1.1 device.
const char *const kRtExtensions11[] = {"VK_KHR_buffer_device_address", "VK_EXT_descriptor_indexing", "VK_KHR_shader_float_controls",
                                       "VK_KHR_spirv_1_4"};

void chain(VkPhysicalDeviceFeatures2 *head, void *entry)
{
    auto *e = static_cast<VkBaseOutStructure *>(entry);
    e->pNext = static_cast<VkBaseOutStructure *>(head->pNext);
    head->pNext = e;
}

// The physical device QRhi chooses without an adapter request: the index of
// QT_VK_PHYSICAL_DEVICE_INDEX, else the first.
VkPhysicalDevice choosePhysicalDevice(QVulkanInstance *inst)
{
    QVulkanFunctions *f = inst->functions();
    uint32_t count = 0;
    f->vkEnumeratePhysicalDevices(inst->vkInstance(), &count, nullptr);
    if (!count)
        return VK_NULL_HANDLE;
    QVarLengthArray<VkPhysicalDevice, 4> devs(count);
    if (f->vkEnumeratePhysicalDevices(inst->vkInstance(), &count, devs.data()) != VK_SUCCESS || !count)
        return VK_NULL_HANDLE;
    int requested = -1;
    if (qEnvironmentVariableIsSet("QT_VK_PHYSICAL_DEVICE_INDEX"))
        requested = qEnvironmentVariableIntValue("QT_VK_PHYSICAL_DEVICE_INDEX");
    if (requested < 0)
        return devs[0];
    return requested < int(count) ? devs[requested] : VkPhysicalDevice(VK_NULL_HANDLE);
}

// What a device with ray-traced reflections is created with: the features
// QRhi enables on its own devices (all the supported ones, qrhivulkan.cpp)
// and the ray tracing ones.
struct DeviceSetup {
    QVersionNumber api;
    QByteArrayList available;
    VkPhysicalDeviceFeatures2 features{};
    VkPhysicalDeviceVulkan11Features f11{};
    VkPhysicalDeviceVulkan12Features f12{};
    VkPhysicalDeviceVulkan13Features f13{};
    VkPhysicalDeviceMultiviewFeatures multiview{};
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR shadingRate{};
    VkPhysicalDeviceBufferDeviceAddressFeatures bda{};
    VkPhysicalDeviceDescriptorIndexingFeatures indexing{};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{};
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{};
    bool has(const char *ext) const { return available.contains(QByteArray(ext)); }
};

// Fills `s` for `pd` and says whether it offers ray-traced reflections.
bool queryDevice(QVulkanInstance *inst, VkPhysicalDevice pd, DeviceSetup *s, QString *why)
{
    QVulkanFunctions *f = inst->functions();
    auto no = [&](const QString &w) {
        if (why)
            *why = w;
        return false;
    };
    VkPhysicalDeviceProperties props{};
    f->vkGetPhysicalDeviceProperties(pd, &props);
    QVersionNumber api = inst->apiVersion().isNull() ? QVersionNumber(1, 0) : QVersionNumber(inst->apiVersion().majorVersion(), inst->apiVersion().minorVersion());
    const QVersionNumber devApi(VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion));
    if (devApi < api)
        api = devApi;
    s->api = api;
    // A software rasterizer (llvmpipe) may offer ray queries, at seconds per frame: not used
    // unless OBC_RT_ALLOW_CPU is set (tests of the Vulkan usage on a second implementation).
    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && !qEnvironmentVariableIntValue("OBC_RT_ALLOW_CPU"))
        return no(QStringLiteral("%1 is a software device").arg(QString::fromUtf8(props.deviceName)));
    if (api < QVersionNumber(1, 1))
        return no(QStringLiteral("Vulkan 1.1 is needed"));
    uint32_t n = 0;
    f->vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr);
    QList<VkExtensionProperties> exts(n);
    if (n)
        f->vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, exts.data());
    for (const VkExtensionProperties &e : std::as_const(exts))
        s->available.append(QByteArray(e.extensionName));
    for (const char *e : kRtExtensions)
        if (!s->has(e))
            return no(QStringLiteral("%1 has no %2").arg(QString::fromUtf8(props.deviceName), QLatin1String(e)));
    const bool api12 = api >= QVersionNumber(1, 2);
    if (!api12)
        for (const char *e : kRtExtensions11)
            if (!s->has(e))
                return no(QStringLiteral("%1 has no %2").arg(QString::fromUtf8(props.deviceName), QLatin1String(e)));

    s->features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    s->shadingRate.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
    s->f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    s->f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    s->f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    s->multiview.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
    s->bda.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
    s->indexing.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
    s->as.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    s->rayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    // As QRhi: the shading rate extension's features, then the core structs
    // of the run-time version (1.2+: the Vulkan1xFeatures; 1.1: multiview).
    if (s->has("VK_KHR_fragment_shading_rate"))
        chain(&s->features, &s->shadingRate);
    if (api12) {
        chain(&s->features, &s->f11);
        chain(&s->features, &s->f12);
        if (api >= QVersionNumber(1, 3))
            chain(&s->features, &s->f13);
    } else {
        chain(&s->features, &s->multiview);
        chain(&s->features, &s->bda);
        chain(&s->features, &s->indexing);
    }
    chain(&s->features, &s->as);
    chain(&s->features, &s->rayQuery);
    f->vkGetPhysicalDeviceFeatures2(pd, &s->features);

    const bool bda = api12 ? s->f12.bufferDeviceAddress : s->bda.bufferDeviceAddress;
    const bool arrays = api12 ? (s->f12.runtimeDescriptorArray && s->f12.shaderSampledImageArrayNonUniformIndexing && s->f12.descriptorBindingPartiallyBound)
                              : (s->indexing.runtimeDescriptorArray && s->indexing.shaderSampledImageArrayNonUniformIndexing
                                 && s->indexing.descriptorBindingPartiallyBound);
    if (!s->as.accelerationStructure || !s->rayQuery.rayQuery || !bda || !arrays)
        return no(QStringLiteral("%1 lacks a ray tracing feature").arg(QString::fromUtf8(props.deviceName)));
    // Only what the reflections use of the two extensions; no robustness (as QRhi).
    s->as.accelerationStructureCaptureReplay = VK_FALSE;
    s->as.accelerationStructureIndirectBuild = VK_FALSE;
    s->as.accelerationStructureHostCommands = VK_FALSE;
    s->as.descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE;
    s->bda.bufferDeviceAddressCaptureReplay = VK_FALSE;
    s->bda.bufferDeviceAddressMultiDevice = VK_FALSE;
    s->features.features.robustBufferAccess = VK_FALSE;
    s->f13.robustImageAccess = VK_FALSE;
    return true;
}

struct DeviceKeeper {
    QVulkanInstance *inst = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    ~DeviceKeeper()
    {
        if (!dev)
            return;
        {
            QMutexLocker lock(&s_devicesMutex);
            s_rtDevices.remove(quintptr(dev));
        }
        inst->deviceFunctions(dev)->vkDestroyDevice(dev, nullptr);
        inst->resetDeviceFunctions(dev);
    }
};

} // namespace

void prepareRtInstance(QVulkanInstance *inst)
{
    if (requestedReflections() != ReflectionsEngine::RayTraced)
        return;
    const QVersionNumber v = inst->apiVersion();
    if (v.isNull() || v < QVersionNumber(1, 1))
        inst->setApiVersion(QVersionNumber(1, 1));
}

QRhi *createVulkanRhi(QRhiVulkanInitParams *params, QRhi::Flags flags, std::shared_ptr<void> *keeper)
{
    QVulkanInstance *inst = params->inst;
    if (!keeper || !inst || requestedReflections() != ReflectionsEngine::RayTraced)
        return QRhi::create(QRhi::Vulkan, params, flags);

    static std::once_flag logged;
    auto fallBack = [&](const QString &why) {
        std::call_once(logged, [&] {
            qInfo("obcrender: ray-traced reflections are not available (%s); screen-space reflections are used", qPrintable(why));
        });
        return QRhi::create(QRhi::Vulkan, params, flags);
    };
    QVulkanFunctions *f = inst->functions();
    const VkPhysicalDevice pd = choosePhysicalDevice(inst);
    if (!pd)
        return fallBack(QStringLiteral("no Vulkan device"));
    DeviceSetup setup;
    QString why;
    if (!queryDevice(inst, pd, &setup, &why))
        return fallBack(why);

    // The queue family, as QRhi: graphics (+ present on the window), preferring one with compute.
    uint32_t qn = 0;
    f->vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
    QList<VkQueueFamilyProperties> families(qn);
    f->vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, families.data());
    std::optional<uint32_t> family;
    for (uint32_t i = 0; i < qn && !family; ++i)
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
            && (!params->window || inst->supportsPresent(pd, i, params->window)))
            family = i;
    if (!family)
        return fallBack(QStringLiteral("no graphics and compute queue"));

    // The extensions QRhi enables (qrhivulkan.cpp), the caller's, QT_VULKAN_DEVICE_EXTENSIONS, and ours.
    QByteArrayList extensions;
    auto want = [&](const QByteArray &e) {
        if (!e.isEmpty() && !extensions.contains(e) && setup.available.contains(e))
            extensions.append(e);
    };
    want("VK_KHR_swapchain");
    if (inst->extensions().contains(QByteArrayLiteral("VK_KHR_get_physical_device_properties2"))) {
        want("VK_KHR_portability_subset");
        want("VK_EXT_vertex_attribute_divisor");
    }
    want("VK_KHR_create_renderpass2");
    want("VK_KHR_depth_stencil_resolve");
    want("VK_KHR_fragment_shading_rate");
    for (const QByteArray &e : std::as_const(params->deviceExtensions))
        want(e);
    for (const QByteArray &e : qgetenv("QT_VULKAN_DEVICE_EXTENSIONS").split(';'))
        want(e);
    for (const char *e : kRtExtensions)
        want(e);
    if (setup.api < QVersionNumber(1, 2))
        for (const char *e : kRtExtensions11)
            want(e);
    QList<const char *> names;
    for (const QByteArray &e : std::as_const(extensions))
        names.append(e.constData());
    QList<const char *> layers;
    if (inst->layers().contains("VK_LAYER_KHRONOS_validation"))
        layers.append("VK_LAYER_KHRONOS_validation");

    const float priority[] = {0};
    VkDeviceQueueCreateInfo queue{};
    queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue.queueFamilyIndex = *family;
    queue.queueCount = 1;
    queue.pQueuePriorities = priority;
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledLayerCount = uint32_t(layers.size());
    info.ppEnabledLayerNames = layers.constData();
    info.enabledExtensionCount = uint32_t(names.size());
    info.ppEnabledExtensionNames = names.constData();
    info.pNext = &setup.features;
    VkDevice dev = VK_NULL_HANDLE;
    const VkResult err = f->vkCreateDevice(pd, &info, nullptr, &dev);
    if (err != VK_SUCCESS || !dev)
        return fallBack(QStringLiteral("vkCreateDevice with the ray tracing features failed (%1)").arg(int(err)));

    auto holder = std::make_shared<DeviceKeeper>();
    holder->inst = inst;
    holder->dev = dev;
    QRhiVulkanNativeHandles import;
    import.physDev = pd;
    import.dev = dev;
    import.gfxQueueFamilyIdx = int(*family);
    import.gfxQueueIdx = 0;
    QRhi *rhi = QRhi::create(QRhi::Vulkan, params, flags, &import);
    if (!rhi) {
        holder.reset();
        return fallBack(QStringLiteral("QRhi did not take the ray tracing device"));
    }
    {
        QMutexLocker lock(&s_devicesMutex);
        s_rtDevices.insert(quintptr(dev));
    }
    *keeper = holder;
    return rhi;
}

bool rtReflectionsEnabled(QRhi *rhi)
{
    if (!rhi || rhi->backend() != QRhi::Vulkan)
        return false;
    const auto *h = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    if (!h || !h->dev)
        return false;
    QMutexLocker lock(&s_devicesMutex);
    return s_rtDevices.contains(quintptr(h->dev));
}

bool rtReflectionsSupported(QVulkanInstance *inst)
{
    if (!inst || !inst->isValid())
        return false;
    const VkPhysicalDevice pd = choosePhysicalDevice(inst);
    DeviceSetup setup;
    return pd && queryDevice(inst, pd, &setup, nullptr);
}

bool rtReflectionsSupported()
{
    static const bool supported = [] {
        const QString env = qEnvironmentVariable("OBC_RHI").toLower();
        if (env == QLatin1String("gl") || env == QLatin1String("opengl"))
            return false;
        QVulkanInstance inst;
        inst.setApiVersion(QVersionNumber(1, 1));
        return inst.create() && rtReflectionsSupported(&inst);
    }();
    return supported;
}

#else // !QT_CONFIG(vulkan)

bool rtReflectionsEnabled(QRhi *) { return false; }
bool rtReflectionsSupported() { return false; }

#endif

} // namespace obc::render
