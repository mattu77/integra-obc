#include "RtReflections.h"

#include "Environment.h"
#include "PostPass.h"
#include "RtDevice.h"

#include <QFile>
#include <QHash>
#include <QtMath>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

#if OBC_VULKAN
#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#endif

namespace obc::render {

bool rtReflected(const DrawItem &i)
{
    // Not an item without colour (Key DRAW_RGB off): it is not in the picture, so not in a reflection.
    return i.mesh && !i.particles && !i.maskSource && i.drawColour && !i.wireframe && !i.glowSplat && i.material.kind != MaterialInfo::Invisible && i.alpha > 1.0 / 255;
}

#if !OBC_VULKAN

struct RtReflections::Private {};
RtReflections::RtReflections() = default;
RtReflections::~RtReflections() = default;
std::unique_ptr<RtReflections> RtReflections::create(QRhi *, QString *error)
{
    if (error)
        *error = QStringLiteral("no Vulkan in this build");
    return nullptr;
}
bool RtReflections::trace(QRhiCommandBuffer *, const RtFrame &, QString *) { return false; }
RtReflections::Stats RtReflections::stats() const { return {}; }

#else

namespace {

// rtreflect.comp
constexpr int MaxLights = 16, MaxShadowLightsRt = 4, MaxTextures = 128, VertexFloats = 15, MaxClipPlanes = 6;
constexpr uint32_t MaskReflect = 1, MaskShadow = 2;
constexpr int TextureBinding = 10;
// Frames (trace() calls) a released object is kept: more than the frames a QRhi
// has in flight (two swapchain slots; the view service's deferred offscreen frames).
constexpr quint64 ReleaseDelay = 16;
constexpr quint64 EvictAfter = 120;                // as the renderer's meshes
constexpr quint64 BuildTrianglesPerFrame = 2000000; // bottom-level builds per frame (the first always)
constexpr int MaxMeshes = 3000;                    // device allocations stay well under the limit
constexpr VkDeviceSize ReusePoolBytes = 64u << 20;

struct ParamsBlock { // std140 `Params`
    float proj[16], view[16], invView[16], reproj[16];
    float size[4], params[4], params2[4], params3[4], params4[4], cameraPos[4], envParams[4];
    float envBand[PrefilteredEnvironment::Levels][4];
    float envSh[9][4];
    float lightPos[MaxLights][4], lightDir[MaxLights][4], lightColor[MaxLights][4], lightCone[MaxLights][4], lightAxis[MaxLights][4],
        lightShadow[MaxLights][4];
};
static_assert(PrefilteredEnvironment::Levels == 11, "EnvLevels of rtreflect.comp");
static_assert(sizeof(ParamsBlock) == 4 * 64 + 7 * 16 + 11 * 16 + 9 * 16 + 6 * 16 * MaxLights, "std140 layout of rtreflect.comp Params");

struct RtInstanceRecord { // std430 `Instance`
    uint32_t addr[4];
    float base[4], emissive[4], pbr[4], env[4], texRow0[4], texRow1[4], diffuse[4], ambient[4];
    float clip[MaxClipPlanes][4];
};
static_assert(sizeof(RtInstanceRecord) == 15 * 16, "std430 layout of rtreflect.comp Instance");

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

VkDeviceSize alignUp(VkDeviceSize v, VkDeviceSize a) { return a ? (v + a - 1) / a * a : v; }

VkFormat vkFormat(QRhiTexture::Format f)
{
    switch (f) {
    case QRhiTexture::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
    case QRhiTexture::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case QRhiTexture::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

} // namespace

struct RtReflections::Private {
    QRhi *rhi = nullptr;
    QVulkanInstance *inst = nullptr;
    QVulkanFunctions *f = nullptr;
    QVulkanDeviceFunctions *df = nullptr;
    VkPhysicalDevice physDev = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    VkDeviceSize scratchAlign = 1;

    PFN_vkGetBufferDeviceAddressKHR getBufferAddress = nullptr;
    PFN_vkCreateAccelerationStructureKHR createAs = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroyAs = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR buildSizes = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR cmdBuild = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR asAddress = nullptr;

    struct Buf {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        VkBufferUsageFlags usage = 0;
        VkDeviceAddress addr = 0;
        void *map = nullptr;
    };
    quint64 bytes = 0; // device memory held
    quint64 failAfter = 0; // OBC_RT_FAIL_AFTER=<n> (tests): trace() fails from its n-th call on

    quint64 frame = 0;
    struct Trash {
        quint64 at;
        std::function<void()> free;
    };
    std::vector<Trash> trash;
    QList<Buf> reuse; // released mesh buffers, taken again by size
    VkDeviceSize reuseBytes = 0;

    // A mesh: one buffer with its vertices, indices and the acceleration structure.
    struct Blas {
        Buf buf;
        VkAccelerationStructureKHR as = VK_NULL_HANDLE;
        VkDeviceAddress asAddr = 0, vertexAddr = 0, indexAddr = 0;
        quint32 triangles = 0;
        quint64 used = 0;
        const void *owner = nullptr;
        bool shared = false;
        // A mesh skinned on the card: the pose the structure was built from, and what
        // building it again needs.
        std::shared_ptr<const SkinPose> pose;
        quint32 vertices = 0;
        VkDeviceSize scratchSize = 0;
    };
    QHash<quint64, Blas> meshes; // by content (a mesh skinned on the card: by node and stored mesh)
    QHash<const void *, quint64> ownerKeys;
    bool meshLimitLogged = false;

    Buf scratch, instanceBuf, recordBuf, paramsBuf, tlasBuf;
    VkAccelerationStructureKHR tlas = VK_NULL_HANDLE;
    quint32 tlasCapacity = 0;
    VkDeviceSize tlasScratch = 0;
    struct Staging {
        Buf buf;
        quint64 freeAt = 0, used = 0;
    };
    QList<Staging> stagings;

    VkShaderModule shader = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkSampler nearest = VK_NULL_HANDLE, linear = VK_NULL_HANDLE;
    VkSampler material[4] = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE}; // clampU · 2 + clampV

    // The descriptor set of the current bindings; a new one when anything it names changes.
    QList<quint64> signature;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    QList<VkImageView> views;

    Stats stats;

    // ---- memory ----

    bool allocate(Buf *b, VkDeviceSize size, VkBufferUsageFlags usage, bool host)
    {
        VkBufferCreateInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = size;
        bi.usage = usage;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (df->vkCreateBuffer(dev, &bi, nullptr, &b->buf) != VK_SUCCESS)
            return false;
        VkMemoryRequirements req{};
        df->vkGetBufferMemoryRequirements(dev, b->buf, &req);
        const VkMemoryPropertyFlags want = host ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
                                                : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        int type = -1;
        for (uint32_t i = 0; i < memory.memoryTypeCount && type < 0; ++i)
            if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want)
                type = int(i);
        if (type < 0 && !host) // no device-local type for it: any
            for (uint32_t i = 0; i < memory.memoryTypeCount && type < 0; ++i)
                if (req.memoryTypeBits & (1u << i))
                    type = int(i);
        VkMemoryAllocateFlagsInfo flags{};
        flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = uint32_t(std::max(type, 0));
        if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)
            ai.pNext = &flags;
        if (type < 0 || df->vkAllocateMemory(dev, &ai, nullptr, &b->mem) != VK_SUCCESS
            || df->vkBindBufferMemory(dev, b->buf, b->mem, 0) != VK_SUCCESS) {
            df->vkDestroyBuffer(dev, b->buf, nullptr);
            if (b->mem)
                df->vkFreeMemory(dev, b->mem, nullptr);
            *b = {};
            return false;
        }
        b->size = size;
        b->usage = usage;
        if (host && df->vkMapMemory(dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->map) != VK_SUCCESS) {
            destroy(b);
            return false;
        }
        if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
            VkBufferDeviceAddressInfo info{};
            info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
            info.buffer = b->buf;
            b->addr = getBufferAddress(dev, &info);
        }
        bytes += size;
        return true;
    }

    void destroy(Buf *b)
    {
        if (b->buf)
            df->vkDestroyBuffer(dev, b->buf, nullptr);
        if (b->mem) {
            df->vkFreeMemory(dev, b->mem, nullptr); // unmaps
            bytes -= std::min<quint64>(bytes, b->size);
        }
        *b = {};
    }

    // Destroyed once no frame in flight can use it.
    void later(std::function<void()> free) { trash.push_back({frame + ReleaseDelay, std::move(free)}); }
    void retire(Buf *b)
    {
        if (b->buf) {
            const Buf old = *b;
            later([this, old] {
                Buf o = old;
                destroy(&o);
            });
        }
        *b = {};
    }
    void collect(bool all)
    {
        // Entries are appended in frame order; a free may append (never the case today) — index loop.
        size_t n = 0;
        while (n < trash.size() && (all || trash[n].at <= frame))
            ++n;
        if (!n)
            return;
        std::vector<Trash> due(std::make_move_iterator(trash.begin()), std::make_move_iterator(trash.begin() + qsizetype(n)));
        trash.erase(trash.begin(), trash.begin() + qsizetype(n));
        for (Trash &t : due)
            t.free();
    }

    // A persistent buffer of at least `size` (grown by half; the old one retired). True when it was replaced.
    bool ensure(Buf *b, VkDeviceSize size, VkBufferUsageFlags usage, bool *ok)
    {
        if (b->buf && b->size >= size)
            return false;
        retire(b);
        *ok = allocate(b, std::max<VkDeviceSize>(size + size / 2, 256), usage, false) && *ok;
        return true;
    }

    // ---- meshes ----

    void releaseBlas(Blas *m, bool poolBuffer)
    {
        const VkAccelerationStructureKHR as = m->as;
        const Buf buf = m->buf;
        later([this, as, buf, poolBuffer] {
            if (as)
                destroyAs(dev, as, nullptr);
            Buf b = buf;
            if (poolBuffer && b.buf && reuseBytes + b.size <= ReusePoolBytes && reuse.size() < 256) {
                reuse.append(b);
                reuseBytes += b.size;
            } else {
                destroy(&b);
            }
        });
        *m = {};
    }

    struct PendingBuild {
        quint64 key = 0;
        VkDeviceSize stagingOffset = 0, vertexBytes = 0, indexOffset = 0, indexBytes = 0, scratchOffset = 0;
        quint32 vertices = 0, triangles = 0;
        bool fast = false;
        // A mesh skinned on the card: its vertices are copied from this buffer (the staging
        // data then holds the indices only, and nothing when the structure is built again).
        VkBuffer cardVertices = VK_NULL_HANDLE;
        VkDeviceSize stagedIndexBytes = 0;
    };

    void destroyDescriptors(bool now)
    {
        const VkDescriptorPool p = pool;
        const QList<VkImageView> v = views;
        auto free = [this, p, v] {
            for (VkImageView view : v)
                df->vkDestroyImageView(dev, view, nullptr);
            if (p)
                df->vkDestroyDescriptorPool(dev, p, nullptr);
        };
        if (now)
            free();
        else if (p || !v.isEmpty())
            later(free);
        pool = VK_NULL_HANDLE;
        set = VK_NULL_HANDLE;
        views.clear();
        signature.clear();
    }

    void releaseAll()
    {
        if (!dev)
            return;
        df->vkDeviceWaitIdle(dev);
        collect(true);
        destroyDescriptors(true);
        for (Blas &m : meshes) {
            if (m.as)
                destroyAs(dev, m.as, nullptr);
            destroy(&m.buf);
        }
        meshes.clear();
        ownerKeys.clear();
        collect(true);
        for (Buf &b : reuse)
            destroy(&b);
        reuse.clear();
        reuseBytes = 0;
        if (tlas)
            destroyAs(dev, tlas, nullptr);
        tlas = VK_NULL_HANDLE;
        for (Buf *b : {&scratch, &instanceBuf, &recordBuf, &paramsBuf, &tlasBuf})
            destroy(b);
        for (Staging &s : stagings)
            destroy(&s.buf);
        stagings.clear();
        if (pipeline)
            df->vkDestroyPipeline(dev, pipeline, nullptr);
        if (pipelineLayout)
            df->vkDestroyPipelineLayout(dev, pipelineLayout, nullptr);
        if (setLayout)
            df->vkDestroyDescriptorSetLayout(dev, setLayout, nullptr);
        if (shader)
            df->vkDestroyShaderModule(dev, shader, nullptr);
        for (VkSampler s : {nearest, linear, material[0], material[1], material[2], material[3]})
            if (s)
                df->vkDestroySampler(dev, s, nullptr);
        pipeline = VK_NULL_HANDLE;
        pipelineLayout = VK_NULL_HANDLE;
        setLayout = VK_NULL_HANDLE;
        shader = VK_NULL_HANDLE;
        nearest = linear = VK_NULL_HANDLE;
        material[0] = material[1] = material[2] = material[3] = VK_NULL_HANDLE;
        dev = VK_NULL_HANDLE;
    }

    bool init(QString *error);
};

RtReflections::RtReflections() : d(std::make_unique<Private>()) {}
RtReflections::~RtReflections() { d->releaseAll(); }
RtReflections::Stats RtReflections::stats() const
{
    Stats s = d->stats;
    s.meshes = int(d->meshes.size());
    s.bytes = d->bytes;
    return s;
}

bool RtReflections::Private::init(QString *error)
{
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    const auto *h = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    if (!h || !h->dev || !h->inst)
        return fail(QStringLiteral("no Vulkan handles"));
    inst = h->inst;
    physDev = h->physDev;
    f = inst->functions();
    df = inst->deviceFunctions(h->dev);
    const auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(inst->getInstanceProcAddr("vkGetDeviceProcAddr"));
    if (!gdpa)
        return fail(QStringLiteral("no vkGetDeviceProcAddr"));
    auto fn = [&](const char *name) { return gdpa(h->dev, name); };
    getBufferAddress = reinterpret_cast<PFN_vkGetBufferDeviceAddressKHR>(fn("vkGetBufferDeviceAddress"));
    if (!getBufferAddress)
        getBufferAddress = reinterpret_cast<PFN_vkGetBufferDeviceAddressKHR>(fn("vkGetBufferDeviceAddressKHR"));
    createAs = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(fn("vkCreateAccelerationStructureKHR"));
    destroyAs = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(fn("vkDestroyAccelerationStructureKHR"));
    buildSizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(fn("vkGetAccelerationStructureBuildSizesKHR"));
    cmdBuild = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(fn("vkCmdBuildAccelerationStructuresKHR"));
    asAddress = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(fn("vkGetAccelerationStructureDeviceAddressKHR"));
    if (!getBufferAddress || !createAs || !destroyAs || !buildSizes || !cmdBuild || !asAddress)
        return fail(QStringLiteral("the ray tracing entry points are missing"));
    dev = h->dev; // from here on releaseAll() has work
    failAfter = quint64(std::max(0, qEnvironmentVariableIntValue("OBC_RT_FAIL_AFTER")));
    f->vkGetPhysicalDeviceMemoryProperties(physDev, &memory);
    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps{};
    asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
    VkPhysicalDeviceProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props.pNext = &asProps;
    f->vkGetPhysicalDeviceProperties2(physDev, &props);
    scratchAlign = std::max<VkDeviceSize>(asProps.minAccelerationStructureScratchOffsetAlignment, 16);

    // The shader: SPIR-V out of the .qsb (qsb compiles GL_EXT_ray_query; QRhi itself cannot use it).
    QFile file(QStringLiteral(":/obcrender/shaders/rtreflect.comp.qsb"));
    if (!file.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("rtreflect.comp.qsb is missing from the resources"));
    const QShader qs = QShader::fromSerialized(file.readAll());
    QByteArray spirv;
    for (const QShaderKey &k : qs.availableShaders())
        if (k.source() == QShader::SpirvShader)
            spirv = qs.shader(k).shader();
    if (spirv.isEmpty() || spirv.size() % 4)
        return fail(QStringLiteral("rtreflect.comp.qsb holds no SPIR-V"));
    VkShaderModuleCreateInfo sm{};
    sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    sm.codeSize = size_t(spirv.size());
    sm.pCode = reinterpret_cast<const uint32_t *>(spirv.constData());
    if (df->vkCreateShaderModule(dev, &sm, nullptr, &shader) != VK_SUCCESS)
        return fail(QStringLiteral("vkCreateShaderModule failed"));

    const VkDescriptorType types[TextureBinding + 1] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,              VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    VkDescriptorSetLayoutBinding bindings[TextureBinding + 1]{};
    VkDescriptorBindingFlags bindingFlags[TextureBinding + 1]{};
    for (int i = 0; i <= TextureBinding; ++i) {
        bindings[i].binding = uint32_t(i);
        bindings[i].descriptorType = types[i];
        bindings[i].descriptorCount = i == TextureBinding ? MaxTextures : 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    bindingFlags[TextureBinding] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo bf{};
    bf.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    bf.bindingCount = TextureBinding + 1;
    bf.pBindingFlags = bindingFlags;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.pNext = &bf;
    li.bindingCount = TextureBinding + 1;
    li.pBindings = bindings;
    if (df->vkCreateDescriptorSetLayout(dev, &li, nullptr, &setLayout) != VK_SUCCESS)
        return fail(QStringLiteral("vkCreateDescriptorSetLayout failed"));
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &setLayout;
    if (df->vkCreatePipelineLayout(dev, &pl, nullptr, &pipelineLayout) != VK_SUCCESS)
        return fail(QStringLiteral("vkCreatePipelineLayout failed"));
    VkComputePipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = shader;
    ci.stage.pName = "main";
    ci.layout = pipelineLayout;
    if (df->vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline) != VK_SUCCESS)
        return fail(QStringLiteral("vkCreateComputePipelines failed"));

    auto sampler = [&](VkFilter filter, VkSamplerMipmapMode mip, VkSamplerAddressMode u, VkSamplerAddressMode v, VkSampler *s) {
        VkSamplerCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = si.minFilter = filter;
        si.mipmapMode = mip;
        si.addressModeU = u;
        si.addressModeV = v;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = VK_LOD_CLAMP_NONE;
        return df->vkCreateSampler(dev, &si, nullptr, s) == VK_SUCCESS;
    };
    const auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, repeat = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    bool ok = sampler(VK_FILTER_NEAREST, VK_SAMPLER_MIPMAP_MODE_NEAREST, clamp, clamp, &nearest)
              && sampler(VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_LINEAR, clamp, clamp, &linear);
    for (int i = 0; i < 4 && ok; ++i)
        ok = sampler(VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_LINEAR, (i & 2) ? clamp : repeat, (i & 1) ? clamp : repeat, &material[i]);
    if (!ok)
        return fail(QStringLiteral("vkCreateSampler failed"));
    return true;
}

std::unique_ptr<RtReflections> RtReflections::create(QRhi *rhi, QString *error)
{
    if (!rtReflectionsEnabled(rhi)) {
        if (error)
            *error = QStringLiteral("the device was not created with ray tracing");
        return nullptr;
    }
    std::unique_ptr<RtReflections> r(new RtReflections);
    r->d->rhi = rhi;
    if (!r->d->init(error))
        return nullptr; // the destructor releases what init() made
    return r;
}

bool RtReflections::trace(QRhiCommandBuffer *cb, const RtFrame &fr, QString *error)
{
    Private &p = *d;
    std::vector<Private::PendingBuild> builds;
    auto fail = [&](const QString &e) {
        // Structures queued for a build that is not recorded now hold nothing.
        for (const Private::PendingBuild &b : builds) {
            auto it = p.meshes.find(b.key);
            if (it != p.meshes.end()) {
                p.releaseBlas(&*it, false);
                p.meshes.erase(it);
            }
        }
        builds.clear();
        if (error)
            *error = e;
        return false;
    };
    if (!p.dev || !fr.scene || !fr.normalDepth || !fr.material || !fr.dfg || !fr.out || !fr.outWeight)
        return fail(QStringLiteral("ray-traced reflections without their inputs"));
    if (fr.out->format() != QRhiTexture::RGBA16F || fr.outWeight->format() != QRhiTexture::RGBA16F)
        return fail(QStringLiteral("the reflection targets are not RGBA16F"));
    const EvaluatedScene &scene = *fr.scene;
    ++p.frame;
    p.collect(false);
    if (p.failAfter && p.frame >= p.failAfter)
        return fail(QStringLiteral("OBC_RT_FAIL_AFTER, a test of the fallback"));
    p.stats.builtLastFrame = 0;

    // ---- the scene: a bottom-level structure per mesh, an instance and a record per item ----
    QByteArray uploads; // this frame's vertex and index data, then the instances, records and parameters
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    std::vector<RtInstanceRecord> records;
    // Colour textures: one slot per (texture, wrap) pair, in first-use order.
    struct TexSlot {
        QRhiTexture *tex;
        int wrap;
    };
    QList<TexSlot> texSlots;
    QHash<QPair<QRhiTexture *, int>, int> texIndex;
    quint64 builtTriangles = 0;
    VkDeviceSize blasScratch = 0;
    const PrefilteredEnvironment *env = scene.environment.get();
    instances.reserve(size_t(scene.items.size()));
    records.reserve(size_t(scene.items.size()));

    for (qsizetype n = 0; n < scene.items.size(); ++n) {
        const DrawItem &item = scene.items[n];
        const bool reflected = rtReflected(item);
        const bool caster = item.mesh && item.castsShadow && !item.maskSource && !item.wireframe && !item.glowSplat;
        if (!reflected && !caster)
            continue;
        // A skinned mesh: the vertices the renderer deformed on the card, or else its CPU copy.
        VkBuffer cardVertices = VK_NULL_HANDLE;
        if (item.skin && fr.itemSkinBuffers && n < fr.itemSkinBuffers->size() && fr.itemSkinBuffers->at(n)) {
            QRhiBuffer *vb = fr.itemSkinBuffers->at(n);
            const QRhiBuffer::NativeBuffer nb = vb->nativeBuffer();
            if (nb.slotCount == 1 && nb.objects[0] && vb->size() == quint32(item.mesh->vertices.size()) * VertexFloats * sizeof(float))
                cardVertices = *static_cast<const VkBuffer *>(nb.objects[0]);
        }
        const std::shared_ptr<const Mesh> traced = cardVertices || !item.skin ? item.mesh : item.skin->deformed();
        const Mesh &mesh = *traced;
        const quint64 key = cardVertices ? (((mesh.contentKey() ^ quint64(quintptr(item.owner))) * 0x9E3779B97F4A7C15ull) | (quint64(1) << 63)) : mesh.contentKey();
        auto it = p.meshes.find(key);
        if (it != p.meshes.end() && cardVertices && it->pose != item.skin) {
            // The same mesh in a new pose: the structure is built again from the card's
            // vertices (when this frame's budget is spent it keeps the previous pose).
            if (builds.empty() || builtTriangles + it->triangles <= BuildTrianglesPerFrame) {
                Private::PendingBuild b;
                b.key = key;
                b.vertices = it->vertices;
                b.triangles = it->triangles;
                b.fast = true;
                b.vertexBytes = VkDeviceSize(b.vertices) * VertexFloats * sizeof(float);
                b.cardVertices = cardVertices;
                b.scratchOffset = blasScratch;
                blasScratch += alignUp(it->scratchSize, p.scratchAlign);
                builtTriangles += it->triangles;
                builds.push_back(b);
                it->pose = item.skin;
            }
        } else if (it == p.meshes.end()) {
            // The node's previous content, if no one else uses it, is released now
            // (an animated mesh would otherwise pile up until the eviction).
            bool dynamic = false;
            if (item.owner) {
                const quint64 prev = p.ownerKeys.value(item.owner, 0);
                auto old = prev && prev != key ? p.meshes.find(prev) : p.meshes.end();
                if (old != p.meshes.end() && !old->shared && old->owner == item.owner && old->used != p.frame) {
                    p.releaseBlas(&*old, true);
                    p.meshes.erase(old);
                    dynamic = true;
                }
            }
            const QList<quint32> indices = mesh.triangleIndices();
            const quint32 triangles = quint32(indices.size() / 3);
            if (triangles == 0 || mesh.vertices.isEmpty())
                continue;
            if (p.meshes.size() >= MaxMeshes) {
                if (!p.meshLimitLogged)
                    qWarning("obcrender: more than %d meshes: the further ones are not in the ray-traced reflections", MaxMeshes);
                p.meshLimitLogged = true;
                continue;
            }
            if (!builds.empty() && builtTriangles + triangles > BuildTrianglesPerFrame)
                continue; // a later frame builds it
            Private::PendingBuild b;
            b.key = key;
            b.vertices = quint32(mesh.vertices.size());
            b.triangles = triangles;
            b.fast = dynamic || cardVertices;
            b.cardVertices = cardVertices;
            b.vertexBytes = VkDeviceSize(b.vertices) * VertexFloats * sizeof(float);
            b.indexBytes = VkDeviceSize(indices.size()) * sizeof(quint32);
            b.indexOffset = b.vertexBytes;
            // The sizes of its acceleration structure.
            VkAccelerationStructureGeometryKHR geom{};
            geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            geom.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            geom.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            geom.geometry.triangles.vertexStride = VertexFloats * sizeof(float);
            geom.geometry.triangles.maxVertex = b.vertices - 1;
            geom.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
            VkAccelerationStructureBuildGeometryInfoKHR info{};
            info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            info.flags = b.fast ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            info.geometryCount = 1;
            info.pGeometries = &geom;
            VkAccelerationStructureBuildSizesInfoKHR sizes{};
            sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
            p.buildSizes(p.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
            const VkDeviceSize asOffset = alignUp(b.indexOffset + b.indexBytes, 256);
            const VkDeviceSize total = asOffset + sizes.accelerationStructureSize;
            Private::Blas blas;
            for (qsizetype r = 0; r < p.reuse.size(); ++r)
                if (p.reuse[r].size == total) {
                    blas.buf = p.reuse.takeAt(r);
                    p.reuseBytes -= blas.buf.size;
                    break;
                }
            if (!blas.buf.buf
                && !p.allocate(&blas.buf, total,
                               VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
                                   | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               false))
                return fail(QStringLiteral("cannot allocate a mesh's acceleration structure (%1 bytes)").arg(total));
            VkAccelerationStructureCreateInfoKHR ci{};
            ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
            ci.buffer = blas.buf.buf;
            ci.offset = asOffset;
            ci.size = sizes.accelerationStructureSize;
            ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            if (p.createAs(p.dev, &ci, nullptr, &blas.as) != VK_SUCCESS) {
                p.destroy(&blas.buf);
                return fail(QStringLiteral("vkCreateAccelerationStructureKHR failed"));
            }
            VkAccelerationStructureDeviceAddressInfoKHR ai{};
            ai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
            ai.accelerationStructure = blas.as;
            blas.asAddr = p.asAddress(p.dev, &ai);
            blas.vertexAddr = blas.buf.addr;
            blas.indexAddr = blas.buf.addr + b.indexOffset;
            blas.triangles = triangles;
            blas.owner = item.owner;
            blas.vertices = b.vertices;
            blas.scratchSize = sizes.buildScratchSize;
            b.stagingOffset = VkDeviceSize(uploads.size());
            if (cardVertices) {
                // The vertices come from the card; only the triangle indices are sent.
                blas.pose = item.skin;
                b.stagedIndexBytes = b.indexBytes;
                uploads.resize(uploads.size() + qsizetype(b.indexBytes));
                std::memcpy(uploads.data() + b.stagingOffset, indices.constData(), size_t(b.indexBytes));
            } else {
                // The data: position, normal, uv, colour (and room for the tangent, the renderer's
                // vertex layout) per vertex; then the triangle indices.
                uploads.resize(uploads.size() + qsizetype(b.vertexBytes + b.indexBytes));
                float *v = reinterpret_cast<float *>(uploads.data() + b.stagingOffset);
                for (const MeshVertex &mv : mesh.vertices) {
                    const float vals[VertexFloats] = {mv.px, mv.py, mv.pz, mv.nx, mv.ny, mv.nz, mv.u, mv.v, mv.r, mv.g, mv.b, mv.a, 0, 0, 0};
                    std::memcpy(v, vals, sizeof vals);
                    v += VertexFloats;
                }
                std::memcpy(uploads.data() + b.stagingOffset + b.vertexBytes, indices.constData(), size_t(b.indexBytes));
            }
            b.scratchOffset = blasScratch;
            blasScratch += alignUp(sizes.buildScratchSize, p.scratchAlign);
            builtTriangles += triangles;
            builds.push_back(b);
            it = p.meshes.insert(key, blas);
        } else if (item.owner && it->owner != item.owner) {
            it->shared = true;
        }
        if (item.owner)
            p.ownerKeys.insert(item.owner, key);
        it->used = p.frame;
        if (instances.size() >= (1u << 24))
            continue;

        // The instance.
        VkAccelerationStructureInstanceKHR vi{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                vi.transform.matrix[r][c] = float(item.world.at(r, c));
        vi.instanceCustomIndex = uint32_t(records.size()) & 0xFFFFFF;
        vi.mask = (reflected ? MaskReflect : 0) | (caster ? MaskShadow : 0);
        // Faces (PRX§1.5, as the colour pass): back faces are culled unless the Expert has
        // BACKSIDE; the front is counter-clockwise in object space, except under a mirroring
        // world matrix without two-sided lighting, where V4 culls by the screen winding.
        const Mat4d &w = item.world;
        const double det = w.at(0, 0) * (w.at(1, 1) * w.at(2, 2) - w.at(1, 2) * w.at(2, 1)) - w.at(0, 1) * (w.at(1, 0) * w.at(2, 2) - w.at(1, 2) * w.at(2, 0))
                         + w.at(0, 2) * (w.at(1, 0) * w.at(2, 1) - w.at(1, 1) * w.at(2, 0));
        if (!std::isfinite(det) || det == 0)
            continue; // a collapsed item has no surface
        // (Vulkan's facing is the sign of the triangle's area in object space as the ray sees it; its
        // default front is what a right-handed viewer calls counter-clockwise, the flag inverts it.)
        const bool inverted = det < 0 && !item.twoSidedLighting;
        const bool cutout = (item.transparent && !item.sharpOpaque) || !item.clipPlanes.isEmpty();
        vi.flags = (item.backside ? VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR : 0)
                   | (inverted ? VK_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE_BIT_KHR : 0)
                   | (cutout ? VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR);
        vi.accelerationStructureReference = it->asAddr;
        instances.push_back(vi);

        // Its record (rtreflect.comp Instance).
        RtInstanceRecord rec{};
        rec.addr[0] = uint32_t(it->vertexAddr);
        rec.addr[1] = uint32_t(it->vertexAddr >> 32);
        rec.addr[2] = uint32_t(it->indexAddr);
        rec.addr[3] = uint32_t(it->indexAddr >> 32);
        const MaterialInfo &m = item.material;
        const bool v4Material = m.kind == MaterialInfo::Phong || m.kind == MaterialInfo::Pbr;
        const bool lit = v4Material && m.lit;
        int flags = 0;
        if (v4Material) {
            put4(rec.base, m.base[0], m.base[1], m.base[2], item.alpha);
            if (mesh.vertexTint)
                flags |= 4;
        } else if (m.kind == MaterialInfo::Classic) {
            // Classic materials are drawn unlit here: max(D, 0.2 · A), an unlit one its stored
            // colour (RM§3), × the vertex colour.
            const auto ch = [&m](size_t i) { return std::clamp(!m.lit && m.unlit ? (*m.unlit)[i] : std::max(m.diffuse[i], 0.2 * m.ambient[i]), 0.0, 1.0); };
            put4(rec.base, ch(0), ch(1), ch(2), item.alpha);
            flags |= 4;
        } else {
            put4(rec.base, 1, 1, 1, item.alpha);
            flags |= 8;
        }
        if (item.vertexColorReplaces)
            flags = (flags & ~4) | 8;
        const bool roughMap = item.v4Maps.slot[V4Maps::Roughness].has_value() && !item.v4Maps.slot[V4Maps::Roughness]->image.isNull();
        const bool metalMap = item.v4Maps.slot[V4Maps::Metallic].has_value() && !item.v4Maps.slot[V4Maps::Metallic]->image.isNull();
        put4(rec.emissive, lit ? m.emissive[0] : 0, lit ? m.emissive[1] : 0, lit ? m.emissive[2] : 0, !lit ? 0 : m.kind == MaterialInfo::Pbr ? 3 : 2);
        // The maps of the other slots are not sampled at a hit: a map counts with its mid value (as ssrRoughness()).
        put4(rec.pbr, std::clamp(m.roughness + (roughMap ? 0.5 * m.roughnessScale : 0.0), 0.0, 1.0),
             std::clamp(m.metallic + (metalMap ? 0.5 * m.metallicScale : 0.0), 0.0, 1.0),
             env && m.kind == MaterialInfo::Pbr ? scene.v4.environmentIntensity / 100 * m.environmentIntensity : 0.0, item.receiverAlpha);
        const double theta = qDegreesToRadians(scene.v4.environmentRotation + m.environmentRotation);
        put4(rec.env, std::cos(theta), std::sin(theta), double(item.lightMask & 0xFFFF), double(item.lightMask >> 16));
        int texture = -1;
        QRhiTexture *tex = item.texture && fr.itemTextures && n < fr.itemTextures->size() ? fr.itemTextures->at(n) : nullptr;
        if (tex && vkFormat(tex->format()) == VK_FORMAT_R8G8B8A8_UNORM) {
            const int wrap = (item.texture->clampU ? 2 : 0) | (item.texture->clampV ? 1 : 0);
            auto ti = texIndex.constFind(qMakePair(tex, wrap));
            if (ti != texIndex.constEnd()) {
                texture = *ti;
            } else if (texSlots.size() < MaxTextures) {
                texture = int(texSlots.size());
                texSlots.append({tex, wrap});
                texIndex.insert(qMakePair(tex, wrap), texture);
            }
        }
        if (item.texture) {
            const TextureInfo &t = *item.texture;
            put4(rec.texRow0, t.affine[0], t.affine[1], t.affine[2], texture);
            if (!v4Material || m.baseColorSrgb)
                flags |= 1;
            if (t.linearMapping)
                flags |= 2;
            put4(rec.texRow1, t.affine[3], t.affine[4], t.affine[5], flags);
        } else {
            put4(rec.texRow0, 1, 0, 0, -1);
            put4(rec.texRow1, 0, 1, 0, flags);
        }
        put4(rec.diffuse, m.v4Diffuse[0], m.v4Diffuse[1], m.v4Diffuse[2], 0);
        const int planes = int(std::min<qsizetype>(item.clipPlanes.size(), MaxClipPlanes));
        put4(rec.ambient, m.v4Ambient[0], m.v4Ambient[1], m.v4Ambient[2], planes);
        for (int k = 0; k < planes; ++k)
            put4(rec.clip[k], item.clipPlanes[k][0], item.clipPlanes[k][1], item.clipPlanes[k][2], item.clipPlanes[k][3]);
        records.push_back(rec);
    }
    // Meshes no frame used for a while (and the owners that named them).
    for (auto it = p.meshes.begin(); it != p.meshes.end();) {
        if (p.frame - it->used > EvictAfter) {
            const quint64 key = it.key();
            p.releaseBlas(&*it, false);
            it = p.meshes.erase(it);
            for (auto o = p.ownerKeys.begin(); o != p.ownerKeys.end();)
                o = o.value() == key ? p.ownerKeys.erase(o) : std::next(o);
        } else {
            ++it;
        }
    }
    p.stats.instances = int(instances.size());
    p.stats.builtLastFrame = int(builds.size());
    p.stats.textures = int(texSlots.size());

    // ---- the frame's parameters ----
    ParamsBlock pb{};
    const V4Settings &v = scene.v4;
    std::memcpy(pb.proj, fr.projection.constData(), sizeof pb.proj);
    std::memcpy(pb.view, fr.view.constData(), sizeof pb.view);
    const QMatrix4x4 invView = fr.view.inverted();
    std::memcpy(pb.invView, invView.constData(), sizeof pb.invView);
    std::memcpy(pb.reproj, fr.reproj.constData(), sizeof pb.reproj);
    put4(pb.size, fr.size.width(), fr.size.height(), fr.outSize.width(), fr.outSize.height());
    const bool history = fr.history && fr.historyValid;
    put4(pb.params, 0.05, std::max(v.ssrFadeDistance, 1.0), 2e-4, history ? p.rhi->mipLevelsForSize(fr.history->pixelSize()) : 1);
    put4(pb.params2, std::max(v.ssrRoughnessScale, 0.0), std::max(v.ssrMaxRoughness, 1e-3), 1.0 /* SsrBlurScale */, history ? 1 : 0);
    int lightCount = 0;
    {
        // The V4 lights as the colour pass takes them (eight per type, in tree order), the first MaxLights.
        int perType[4] = {0, 0, 0, 0}, shadows = 0;
        for (const V4LightInfo &l : scene.v4Lights) {
            if (perType[int(l.type)]++ >= 8 || lightCount >= MaxLights)
                continue;
            const int i = lightCount++;
            const bool area = l.type == V4LightInfo::Area;
            put4(pb.lightPos[i], l.position.x, l.position.y, l.position.z,
                 l.type == V4LightInfo::Directional ? 1 : l.type == V4LightInfo::Point ? 2 : area ? 4 : 3);
            put4(pb.lightDir[i], l.direction.x, l.direction.y, l.direction.z, l.radius);
            put4(pb.lightColor[i], l.color[0], l.color[1], l.color[2], l.diffuseIntensity);
            if (area)
                put4(pb.lightCone[i], 100 * l.scale.x, 100 * l.scale.y, l.specularIntensity, l.ltc ? 1 : 0);
            else
                put4(pb.lightCone[i], std::cos(qDegreesToRadians(l.innerCone / 2)), std::cos(qDegreesToRadians(l.outerCone / 2)), l.specularIntensity,
                     l.ltc ? 1 : 0);
            put4(pb.lightAxis[i], l.axisX.x, l.axisX.y, l.axisX.z, l.layer);
            const bool shadow = l.shadow && !area && shadows < MaxShadowLightsRt;
            if (shadow)
                ++shadows;
            put4(pb.lightShadow[i], shadow ? 1 : 0, l.shadowMask, l.pureShadow ? 1 : 0, 0);
        }
    }
    put4(pb.params3, lightCount, std::clamp(v.ssrBrdfBias, 0.0, 1.0), fr.denoise ? 0 : 1, float(fr.noiseSeed % 4096u));
    put4(pb.params4, std::clamp(v.ssrMinRays, 1, 64), std::clamp(std::max(v.ssrMaxRays, v.ssrMinRays), 1, 64), texSlots.size(),
         scene.camera.view == CameraParams::Perspective ? 1 : 0);
    put4(pb.cameraPos, scene.camera.position.x, scene.camera.position.y, scene.camera.position.z, 1);
    if (env && fr.environment) {
        for (int i = 0; i < PrefilteredEnvironment::Levels; ++i) {
            const PrefilteredEnvironment::Band &b = env->bands[size_t(i)];
            put4(pb.envBand[i], b.y, b.width, b.height, env->atlasSize.height());
        }
        put4(pb.envParams, PrefilteredEnvironment::Levels, DiffuseIblScale, env->atlasSize.width(), env->atlasSize.height());
        for (int j = 0; j < 9; ++j)
            put4(pb.envSh[j], env->irradianceSh[size_t(j)][0], env->irradianceSh[size_t(j)][1], env->irradianceSh[size_t(j)][2], 0);
    }

    // ---- buffers ----
    const quint32 instanceCount = quint32(instances.size());
    bool ok = true;
    const VkBufferUsageFlags dst = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    p.ensure(&p.instanceBuf, std::max<VkDeviceSize>(instanceCount, 1) * sizeof(VkAccelerationStructureInstanceKHR),
             VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | dst, &ok);
    p.ensure(&p.recordBuf, std::max<VkDeviceSize>(instanceCount, 1) * sizeof(RtInstanceRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | dst, &ok);
    p.ensure(&p.paramsBuf, sizeof(ParamsBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | dst, &ok);
    if (!ok)
        return fail(QStringLiteral("cannot allocate the ray tracing buffers"));

    // The top-level structure: sized for a capacity, rebuilt every frame with the frame's instances.
    VkAccelerationStructureGeometryKHR tlasGeom{};
    tlasGeom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    tlasGeom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tlasGeom.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tlasGeom.geometry.instances.data.deviceAddress = p.instanceBuf.addr;
    VkAccelerationStructureBuildGeometryInfoKHR tlasInfo{};
    tlasInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    tlasInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    tlasInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    tlasInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    tlasInfo.geometryCount = 1;
    tlasInfo.pGeometries = &tlasGeom;
    if (!p.tlas || p.tlasCapacity < instanceCount) {
        const quint32 capacity = std::max<quint32>(64, instanceCount + instanceCount / 2);
        VkAccelerationStructureBuildSizesInfoKHR sizes{};
        sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        p.buildSizes(p.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &tlasInfo, &capacity, &sizes);
        if (p.tlas) {
            const VkAccelerationStructureKHR old = p.tlas;
            p.later([&p, old] { p.destroyAs(p.dev, old, nullptr); });
            p.tlas = VK_NULL_HANDLE;
        }
        p.retire(&p.tlasBuf);
        if (!p.allocate(&p.tlasBuf, sizes.accelerationStructureSize,
                        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false))
            return fail(QStringLiteral("cannot allocate the top-level acceleration structure"));
        VkAccelerationStructureCreateInfoKHR ci{};
        ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        ci.buffer = p.tlasBuf.buf;
        ci.size = sizes.accelerationStructureSize;
        ci.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        if (p.createAs(p.dev, &ci, nullptr, &p.tlas) != VK_SUCCESS)
            return fail(QStringLiteral("vkCreateAccelerationStructureKHR (top level) failed"));
        p.tlasCapacity = capacity;
        p.tlasScratch = alignUp(sizes.buildScratchSize, p.scratchAlign);
    }
    p.ensure(&p.scratch, p.tlasScratch + blasScratch + p.scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, &ok);
    if (!ok)
        return fail(QStringLiteral("cannot allocate the build scratch buffer"));
    const VkDeviceAddress scratchBase = alignUp(p.scratch.addr, p.scratchAlign);

    // The staging buffer of this frame: the mesh data, then instances, records, parameters.
    const VkDeviceSize instOffset = alignUp(VkDeviceSize(uploads.size()), 16);
    const VkDeviceSize instBytes = VkDeviceSize(instanceCount) * sizeof(VkAccelerationStructureInstanceKHR);
    const VkDeviceSize recOffset = instOffset + instBytes, recBytes = VkDeviceSize(instanceCount) * sizeof(RtInstanceRecord);
    const VkDeviceSize parOffset = recOffset + recBytes;
    const VkDeviceSize stagingBytes = parOffset + sizeof(ParamsBlock);
    // Free stagings that are idle or big go first (before one is picked: the list moves).
    for (qsizetype i = 0; i < p.stagings.size();) {
        Private::Staging &s = p.stagings[i];
        if (s.freeAt <= p.frame && (p.frame - s.used > EvictAfter || s.buf.size > (8u << 20))) {
            p.destroy(&s.buf);
            p.stagings.removeAt(i);
        } else {
            ++i;
        }
    }
    // The smallest free one that holds the frame, else a new one. One is free again ReleaseDelay
    // frames after its use (a frame in flight may still read it).
    qsizetype pick = -1;
    for (qsizetype i = 0; i < p.stagings.size(); ++i) {
        const Private::Staging &s = p.stagings.at(i);
        if (s.freeAt <= p.frame && s.buf.size >= stagingBytes && (pick < 0 || s.buf.size < p.stagings.at(pick).buf.size))
            pick = i;
    }
    if (pick < 0) {
        Private::Staging s;
        if (!p.allocate(&s.buf, std::max<VkDeviceSize>(stagingBytes, 64 << 10), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true))
            return fail(QStringLiteral("cannot allocate the staging buffer"));
        p.stagings.append(s);
        pick = p.stagings.size() - 1;
    }
    Private::Staging *staging = &p.stagings[pick]; // the list is not changed again in this frame
    staging->freeAt = p.frame + ReleaseDelay;
    staging->used = p.frame;
    if (staging->buf.size < stagingBytes || !staging->buf.map)
        return fail(QStringLiteral("the staging buffer does not hold the frame"));
    char *map = static_cast<char *>(staging->buf.map);
    if (!uploads.isEmpty())
        std::memcpy(map, uploads.constData(), size_t(uploads.size()));
    if (instanceCount) {
        std::memcpy(map + instOffset, instances.data(), size_t(instBytes));
        std::memcpy(map + recOffset, records.data(), size_t(recBytes));
    }
    std::memcpy(map + parOffset, &pb, sizeof pb);

    // ---- the descriptor set ----
    QRhiTexture *historyTex = history ? fr.history : fr.normalDepth;
    QRhiTexture *envTex = env && fr.environment ? fr.environment : fr.normalDepth;
    struct Bound {
        QRhiTexture *tex;
        VkSampler sampler;
        bool storage;
    };
    QList<Bound> bound = {{fr.normalDepth, p.nearest, false}, {fr.material, p.nearest, false}, {historyTex, p.linear, false},
                          {envTex, p.linear, false},          {fr.out, VK_NULL_HANDLE, true},  {fr.outWeight, VK_NULL_HANDLE, true},
                          {fr.dfg, p.linear, false}};
    for (const TexSlot &t : std::as_const(texSlots))
        bound.append({t.tex, p.material[t.wrap], false});
    QList<quint64> signature = {quint64(p.paramsBuf.buf), quint64(p.tlas), quint64(p.recordBuf.buf)};
    for (const Bound &b : std::as_const(bound)) {
        if (vkFormat(b.tex->format()) == VK_FORMAT_UNDEFINED)
            return fail(QStringLiteral("a texture of the ray-traced reflections has an unexpected format"));
        signature << b.tex->globalResourceId() << b.tex->nativeTexture().object << quint64(b.sampler);
    }
    if (signature != p.signature || !p.set) {
        p.destroyDescriptors(false);
        const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
                                                  {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
                                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 + MaxTextures},
                                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2},
                                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
        VkDescriptorPoolCreateInfo pi{};
        pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pi.maxSets = 1;
        pi.poolSizeCount = 5;
        pi.pPoolSizes = poolSizes;
        if (p.df->vkCreateDescriptorPool(p.dev, &pi, nullptr, &p.pool) != VK_SUCCESS)
            return fail(QStringLiteral("vkCreateDescriptorPool failed"));
        VkDescriptorSetAllocateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        si.descriptorPool = p.pool;
        si.descriptorSetCount = 1;
        si.pSetLayouts = &p.setLayout;
        if (p.df->vkAllocateDescriptorSets(p.dev, &si, &p.set) != VK_SUCCESS) {
            p.destroyDescriptors(true);
            return fail(QStringLiteral("vkAllocateDescriptorSets failed"));
        }
        QList<VkDescriptorImageInfo> images(bound.size());
        for (qsizetype i = 0; i < bound.size(); ++i) {
            VkImageViewCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vi.image = VkImage(bound[i].tex->nativeTexture().object);
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = vkFormat(bound[i].tex->format());
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, bound[i].storage ? 1u : VK_REMAINING_MIP_LEVELS, 0, 1};
            VkImageView view = VK_NULL_HANDLE;
            if (p.df->vkCreateImageView(p.dev, &vi, nullptr, &view) != VK_SUCCESS) {
                p.destroyDescriptors(true);
                return fail(QStringLiteral("vkCreateImageView failed"));
            }
            p.views.append(view);
            images[i] = {bound[i].sampler, view, bound[i].storage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        const VkDescriptorBufferInfo paramsInfo{p.paramsBuf.buf, 0, sizeof(ParamsBlock)};
        const VkDescriptorBufferInfo recordInfo{p.recordBuf.buf, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSetAccelerationStructureKHR asWrite{};
        asWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        asWrite.accelerationStructureCount = 1;
        asWrite.pAccelerationStructures = &p.tlas;
        QVarLengthArray<VkWriteDescriptorSet, 12> writes;
        auto write = [&](uint32_t binding, VkDescriptorType type, uint32_t count) -> VkWriteDescriptorSet & {
            VkWriteDescriptorSet w{};
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = p.set;
            w.dstBinding = binding;
            w.descriptorCount = count;
            w.descriptorType = type;
            writes.append(w);
            return writes.last();
        };
        write(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1).pBufferInfo = &paramsInfo;
        write(1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1).pNext = &asWrite;
        for (uint32_t i = 0; i < 4; ++i)
            write(2 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1).pImageInfo = &images[i];
        write(6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1).pImageInfo = &images[4];
        write(7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1).pImageInfo = &images[5];
        write(8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1).pBufferInfo = &recordInfo;
        write(9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1).pImageInfo = &images[6];
        if (!texSlots.isEmpty())
            write(TextureBinding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, uint32_t(texSlots.size())).pImageInfo = &images[7];
        p.df->vkUpdateDescriptorSets(p.dev, uint32_t(writes.size()), writes.constData(), 0, nullptr);
        p.signature = signature;
    }

    // ---- record ----
    cb->beginExternal();
    const auto *cbh = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles());
    const VkCommandBuffer c = cbh ? cbh->commandBuffer : VK_NULL_HANDLE;
    if (!c) {
        cb->endExternal();
        return fail(QStringLiteral("no native command buffer"));
    }
    QVulkanDeviceFunctions *df = p.df;
    auto memoryBarrier = [&](VkPipelineStageFlags srcStage, VkAccessFlags src, VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = src;
        mb.dstAccessMask = dstAccess;
        df->vkCmdPipelineBarrier(c, srcStage, dstStage, 0, 1, &mb, 0, nullptr, 0, nullptr);
    };
    const VkPipelineStageFlags buildStage = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, computeStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               transferStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const VkAccessFlags asRead = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, asWriteAccess = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    // The previous frame's reads of the persistent buffers end before they are written again.
    // (Also the skinning pass's writes of the vertex buffers that are copied from here.)
    memoryBarrier(buildStage | computeStage | transferStage,
                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_UNIFORM_READ_BIT | asRead | asWriteAccess | VK_ACCESS_TRANSFER_WRITE_BIT,
                  transferStage | buildStage, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | asWriteAccess | asRead);
    for (const Private::PendingBuild &b : builds) {
        const Private::Blas &m = p.meshes[b.key];
        if (b.cardVertices) {
            const VkBufferCopy vertices{0, 0, b.vertexBytes};
            df->vkCmdCopyBuffer(c, b.cardVertices, m.buf.buf, 1, &vertices);
            if (b.stagedIndexBytes) {
                const VkBufferCopy indexRegion{b.stagingOffset, b.indexOffset, b.stagedIndexBytes};
                df->vkCmdCopyBuffer(c, staging->buf.buf, m.buf.buf, 1, &indexRegion);
            }
            continue;
        }
        const VkBufferCopy region{b.stagingOffset, 0, b.vertexBytes + b.indexBytes};
        df->vkCmdCopyBuffer(c, staging->buf.buf, m.buf.buf, 1, &region);
    }
    if (instanceCount) {
        const VkBufferCopy ir{instOffset, 0, instBytes}, rr{recOffset, 0, recBytes};
        df->vkCmdCopyBuffer(c, staging->buf.buf, p.instanceBuf.buf, 1, &ir);
        df->vkCmdCopyBuffer(c, staging->buf.buf, p.recordBuf.buf, 1, &rr);
    }
    const VkBufferCopy pr{parOffset, 0, sizeof(ParamsBlock)};
    df->vkCmdCopyBuffer(c, staging->buf.buf, p.paramsBuf.buf, 1, &pr);
    memoryBarrier(transferStage, VK_ACCESS_TRANSFER_WRITE_BIT, buildStage | computeStage, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | asRead | asWriteAccess);
    if (!builds.empty()) {
        std::vector<VkAccelerationStructureGeometryKHR> geoms(builds.size());
        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos(builds.size());
        std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(builds.size());
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> rangePtrs(builds.size());
        for (size_t i = 0; i < builds.size(); ++i) {
            const Private::PendingBuild &b = builds[i];
            const Private::Blas &m = p.meshes[b.key];
            VkAccelerationStructureGeometryKHR &g = geoms[i];
            g = {};
            g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            g.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            g.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            g.geometry.triangles.vertexData.deviceAddress = m.vertexAddr;
            g.geometry.triangles.vertexStride = VertexFloats * sizeof(float);
            g.geometry.triangles.maxVertex = b.vertices - 1;
            g.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
            g.geometry.triangles.indexData.deviceAddress = m.indexAddr;
            VkAccelerationStructureBuildGeometryInfoKHR &info = infos[i];
            info = {};
            info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            info.flags = b.fast ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            info.dstAccelerationStructure = m.as;
            info.geometryCount = 1;
            info.pGeometries = &g;
            info.scratchData.deviceAddress = scratchBase + p.tlasScratch + b.scratchOffset;
            ranges[i] = {b.triangles, 0, 0, 0};
            rangePtrs[i] = &ranges[i];
        }
        p.cmdBuild(c, uint32_t(infos.size()), infos.data(), rangePtrs.data());
        memoryBarrier(buildStage, asWriteAccess, buildStage, asRead);
    }
    tlasInfo.dstAccelerationStructure = p.tlas;
    tlasInfo.scratchData.deviceAddress = scratchBase;
    const VkAccelerationStructureBuildRangeInfoKHR tlasRange{instanceCount, 0, 0, 0};
    const VkAccelerationStructureBuildRangeInfoKHR *tlasRangePtr = &tlasRange;
    p.cmdBuild(c, 1, &tlasInfo, &tlasRangePtr);
    memoryBarrier(buildStage, asWriteAccess, computeStage, asRead | VK_ACCESS_SHADER_READ_BIT);

    // The images: the inputs to SHADER_READ_ONLY, the targets to GENERAL; afterwards back to
    // the layout QRhi tracks (or, for one it never used, SHADER_READ_ONLY, told to QRhi).
    struct Transition {
        QRhiTexture *tex;
        VkImage image;
        VkImageLayout old, during;
    };
    QList<Transition> transitions;
    for (const Bound &b : std::as_const(bound)) {
        const QRhiTexture::NativeTexture nt = b.tex->nativeTexture();
        const VkImage image = VkImage(nt.object);
        bool seen = false;
        for (const Transition &t : std::as_const(transitions))
            seen = seen || t.image == image;
        if (!seen)
            transitions.append({b.tex, image, VkImageLayout(nt.layout), b.storage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    }
    auto imageBarriers = [&](bool before) {
        QVarLengthArray<VkImageMemoryBarrier, 16> list;
        for (Transition &t : transitions) {
            const bool fresh = t.old == VK_IMAGE_LAYOUT_UNDEFINED || t.old == VK_IMAGE_LAYOUT_PREINITIALIZED;
            const VkImageLayout after = fresh ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : t.old;
            VkImageMemoryBarrier ib{};
            ib.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            ib.oldLayout = before ? (fresh ? VK_IMAGE_LAYOUT_UNDEFINED : t.old) : t.during;
            ib.newLayout = before ? t.during : after;
            ib.srcAccessMask = before ? (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT) : (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            ib.dstAccessMask = before ? (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT) : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ib.image = t.image;
            ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
            if (ib.oldLayout != ib.newLayout || t.during == VK_IMAGE_LAYOUT_GENERAL)
                list.append(ib);
            if (!before && fresh)
                t.tex->setNativeLayout(int(after));
        }
        if (!list.isEmpty())
            df->vkCmdPipelineBarrier(c, before ? VkPipelineStageFlags(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) : computeStage, before ? computeStage : VkPipelineStageFlags(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT),
                                     0, 0, nullptr, 0, nullptr, uint32_t(list.size()), list.constData());
    };
    imageBarriers(true);
    df->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
    df->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipelineLayout, 0, 1, &p.set, 0, nullptr);
    df->vkCmdDispatch(c, uint32_t(fr.outSize.width() + 7) / 8, uint32_t(fr.outSize.height() + 7) / 8, 1);
    imageBarriers(false);
    cb->endExternal();
    return true;
}

#endif // OBC_VULKAN

} // namespace obc::render
