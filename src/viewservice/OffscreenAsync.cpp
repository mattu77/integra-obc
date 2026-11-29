#include "OffscreenAsync.h"

#include <QLoggingCategory>
#include <rhi/qrhi.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#if QT_CONFIG(vulkan)
#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#include <QtGui/private/qvulkanfunctions_p.h>
#endif

Q_DECLARE_LOGGING_CATEGORY(lcViewService)

namespace obc::viewservice {

namespace {
constexpr int Ring = 4;     // tokens (fence + 2 timestamp queries each); ≤ 2 frames in flight
constexpr int InFlight = 2; // QRhi's Vulkan frame slots (QVK_FRAMES_IN_FLIGHT)
} // namespace

#if QT_CONFIG(vulkan)

namespace {

// --- the device function interception ----------------------------------------------------------

struct Real {
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    PFN_vkQueueSubmit submit = nullptr;
    PFN_vkWaitForFences wait = nullptr;
    PFN_vkResetFences reset = nullptr;
};
std::mutex g_realMutex;
std::vector<Real> g_real; // one per render thread device (a few at most)

// The deferred submission of the render thread's current endOffscreenFrame().
struct Deferral {
    VkFence ours = VK_NULL_HANDLE;
    VkFence qrhi = VK_NULL_HANDLE; // QRhi's fence, replaced by `ours`
    bool failed = false;           // the substituted submission failed
};
thread_local Deferral *t_deferral = nullptr;
// QRhi's fences replaced so far and not submitted since. They stay unsignalled, and
// Qt 6.12 waits on a slot's fence when it enters the slot again (6.11 does not): that
// wait has nothing to wait for, prepareFrame() already waited for the frame.
thread_local std::vector<VkFence> t_skipped;

bool isSkipped(VkFence f)
{
    return std::find(t_skipped.begin(), t_skipped.end(), f) != t_skipped.end();
}

bool allSkipped(uint32_t count, const VkFence *fences)
{
    return count > 0 && std::all_of(fences, fences + count, isSkipped);
}

Real realForQueue(VkQueue q)
{
    std::lock_guard lock(g_realMutex);
    for (const Real &r : g_real)
        if (r.queue == q)
            return r;
    return {};
}

Real realForDevice(VkDevice d)
{
    std::lock_guard lock(g_realMutex);
    for (const Real &r : g_real)
        if (r.dev == d)
            return r;
    return {};
}

VKAPI_ATTR VkResult VKAPI_CALL hookQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    const Real r = realForQueue(queue);
    if (!r.submit)
        return VK_ERROR_DEVICE_LOST;
    if (t_deferral && fence != VK_NULL_HANDLE && t_deferral->qrhi == VK_NULL_HANDLE && !t_deferral->failed) {
        const VkResult res = r.submit(queue, count, submits, t_deferral->ours);
        if (res == VK_SUCCESS) {
            t_deferral->qrhi = fence;
            if (!isSkipped(fence))
                t_skipped.push_back(fence);
        } else {
            t_deferral->failed = true;
        }
        return res;
    }
    // A real submission of QRhi's fence: from here on it is an ordinary fence again.
    t_skipped.erase(std::remove(t_skipped.begin(), t_skipped.end(), fence), t_skipped.end());
    return r.submit(queue, count, submits, fence);
}

bool isDeferred(uint32_t count, const VkFence *fences)
{
    return t_deferral && t_deferral->qrhi != VK_NULL_HANDLE && count == 1 && fences[0] == t_deferral->qrhi;
}

VKAPI_ATTR VkResult VKAPI_CALL hookWaitForFences(VkDevice dev, uint32_t count, const VkFence *fences, VkBool32 all, uint64_t timeout)
{
    if (isDeferred(count, fences) || allSkipped(count, fences))
        return VK_SUCCESS; // the completion thread waits on our fence instead
    const Real r = realForDevice(dev);
    return r.wait ? r.wait(dev, count, fences, all, timeout) : VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL hookResetFences(VkDevice dev, uint32_t count, const VkFence *fences)
{
    if (isDeferred(count, fences) || allSkipped(count, fences))
        return VK_SUCCESS; // QRhi's fence was never submitted: it stays unsignalled
    const Real r = realForDevice(dev);
    return r.reset ? r.reset(dev, count, fences) : VK_ERROR_DEVICE_LOST;
}

} // namespace

struct OffscreenAsync::D {
    QVulkanDeviceFunctions *df = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    Real real;
    bool hooked = false, async = false;
    VkQueryPool pool = VK_NULL_HANDLE;
    quint64 tsMask = 0;
    double tsPeriodNs = 1;
    struct Token {
        VkFence fence = VK_NULL_HANDLE;
        bool timestamps = false;
    };
    std::array<Token, Ring> tokens;
    int next = 0;

    struct Job {
        int token;
        std::function<void(double)> publish;
    };
    std::mutex mutex;
    std::condition_variable cond, doneCond;
    std::deque<Job> jobs; // submitted, not yet published (oldest first)
    bool stop = false;
    std::thread thread;

    double readGpuMs(int token)
    {
        Token &t = tokens[size_t(token)];
        if (!pool || !t.timestamps)
            return 0;
        t.timestamps = false;
        quint64 ts[2] = {0, 0};
        if (df->vkGetQueryPoolResults(dev, pool, uint32_t(token * 2), 2, sizeof ts, ts, sizeof(quint64), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            return 0;
        const quint64 a = ts[0] & tsMask, b = ts[1] & tsMask;
        return b > a ? double(b - a) * tsPeriodNs / 1e6 : 0;
    }

    void run()
    {
        std::unique_lock lock(mutex);
        while (true) {
            cond.wait(lock, [this] { return stop || !jobs.empty(); });
            if (jobs.empty())
                return;
            // The job stays queued (counted as in flight) until it was published.
            const int token = jobs.front().token;
            const std::function<void(double)> publish = std::move(jobs.front().publish);
            const VkFence fence = tokens[size_t(token)].fence;
            lock.unlock();
            real.wait(dev, 1, &fence, VK_TRUE, UINT64_MAX);
            real.reset(dev, 1, &fence);
            publish(readGpuMs(token));
            lock.lock();
            jobs.pop_front();
            doneCond.notify_all();
        }
    }
};

OffscreenAsync::OffscreenAsync() : d(std::make_unique<D>()) {}

OffscreenAsync::~OffscreenAsync()
{
    shutdown();
}

bool OffscreenAsync::init(QRhi *rhi, QString *why)
{
    if (!rhi || rhi->backend() != QRhi::Vulkan) {
        *why = QStringLiteral("not Vulkan");
        return false;
    }
    const auto *h = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    if (!h || !h->inst || !h->dev || !h->gfxQueue) {
        *why = QStringLiteral("no native handles");
        return false;
    }
    d->dev = h->dev;
    d->df = h->inst->deviceFunctions(h->dev);
    QVulkanFunctions *f = h->inst->functions();
    // GPU timestamps of our own (QRhi's offscreen ones would wait for the GPU).
    VkPhysicalDeviceProperties props{};
    f->vkGetPhysicalDeviceProperties(h->physDev, &props);
    uint32_t nq = 0;
    f->vkGetPhysicalDeviceQueueFamilyProperties(h->physDev, &nq, nullptr);
    std::vector<VkQueueFamilyProperties> qf(nq);
    f->vkGetPhysicalDeviceQueueFamilyProperties(h->physDev, &nq, qf.data());
    const quint32 bits = h->gfxQueueFamilyIdx < nq ? qf[h->gfxQueueFamilyIdx].timestampValidBits : 0;
    if (bits && props.limits.timestampPeriod > 0) {
        VkQueryPoolCreateInfo qi{};
        qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = Ring * 2;
        if (d->df->vkCreateQueryPool(d->dev, &qi, nullptr, &d->pool) != VK_SUCCESS)
            d->pool = VK_NULL_HANDLE;
        d->tsMask = bits >= 64 ? ~quint64(0) : (quint64(1) << bits) - 1;
        d->tsPeriodNs = props.limits.timestampPeriod;
    }
    if (qEnvironmentVariableIntValue("OBC_VIEW_SYNC_FRAMES")) {
        *why = QStringLiteral("OBC_VIEW_SYNC_FRAMES is set");
        return false;
    }
    for (D::Token &t : d->tokens) {
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (d->df->vkCreateFence(d->dev, &fi, nullptr, &t.fence) != VK_SUCCESS) {
            *why = QStringLiteral("vkCreateFence failed");
            return false;
        }
    }
    // Patch the table QRhi calls through (QVulkanInstance keeps one per device).
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(h->inst->getInstanceProcAddr("vkGetDeviceProcAddr"));
    if (!gdpa) {
        *why = QStringLiteral("no vkGetDeviceProcAddr");
        return false;
    }
    QVulkanDeviceFunctionsPrivate *priv = reinterpret_cast<QScopedPointer<QVulkanDeviceFunctionsPrivate> *>(d->df)->data();
    const char *names[3] = {"vkQueueSubmit", "vkWaitForFences", "vkResetFences"};
    const PFN_vkVoidFunction hooks[3] = {reinterpret_cast<PFN_vkVoidFunction>(&hookQueueSubmit), reinterpret_cast<PFN_vkVoidFunction>(&hookWaitForFences),
                                         reinterpret_cast<PFN_vkVoidFunction>(&hookResetFences)};
    PFN_vkVoidFunction reals[3];
    int index[3];
    constexpr int nFuncs = int(sizeof priv->m_funcs / sizeof priv->m_funcs[0]);
    for (int k = 0; k < 3; ++k) {
        reals[k] = gdpa(d->dev, names[k]);
        index[k] = -1;
        int matches = 0;
        for (int i = 0; i < nFuncs; ++i)
            if (reals[k] && priv->m_funcs[i] == reals[k]) {
                index[k] = i;
                ++matches;
            }
        if (matches != 1) {
            *why = QStringLiteral("%1 not found once in Qt's device function table").arg(QLatin1String(names[k]));
            return false;
        }
    }
    d->real.dev = d->dev;
    d->real.queue = h->gfxQueue;
    d->real.submit = reinterpret_cast<PFN_vkQueueSubmit>(reals[0]);
    d->real.wait = reinterpret_cast<PFN_vkWaitForFences>(reals[1]);
    d->real.reset = reinterpret_cast<PFN_vkResetFences>(reals[2]);
    {
        std::lock_guard lock(g_realMutex);
        g_real.push_back(d->real);
    }
    for (int k = 0; k < 3; ++k)
        priv->m_funcs[index[k]] = hooks[k];
    d->hooked = true;
    d->async = true;
    d->thread = std::thread([this] { d->run(); });
    return true;
}

bool OffscreenAsync::asyncAvailable() const
{
    return d->async;
}

int OffscreenAsync::prepareFrame()
{
    std::unique_lock lock(d->mutex);
    // The QRhi frame slot about to be entered was last used two frames ago: that one must be done.
    d->doneCond.wait(lock, [this] { return int(d->jobs.size()) < InFlight; });
    const int token = d->next;
    d->next = (d->next + 1) % Ring;
    return token;
}

void OffscreenAsync::beginTimestamps(QRhiCommandBuffer *cb, int token)
{
    if (!d->pool)
        return;
    cb->beginExternal();
    VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
    d->df->vkCmdResetQueryPool(vcb, d->pool, uint32_t(token * 2), 2);
    d->df->vkCmdWriteTimestamp(vcb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, d->pool, uint32_t(token * 2));
    cb->endExternal();
}

void OffscreenAsync::endTimestamps(QRhiCommandBuffer *cb, int token)
{
    if (!d->pool)
        return;
    cb->beginExternal();
    VkCommandBuffer vcb = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(cb->nativeHandles())->commandBuffer;
    d->df->vkCmdWriteTimestamp(vcb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, d->pool, uint32_t(token * 2 + 1));
    cb->endExternal();
    d->tokens[size_t(token)].timestamps = true;
}

bool OffscreenAsync::endFrame(QRhi *rhi, int token, bool defer, std::function<void(double)> publish, double *gpuMs)
{
    if (defer && d->async) {
        Deferral deferral;
        deferral.ours = d->tokens[size_t(token)].fence;
        t_deferral = &deferral;
        rhi->endOffscreenFrame();
        t_deferral = nullptr;
        if (deferral.qrhi != VK_NULL_HANDLE) {
            std::lock_guard lock(d->mutex);
            d->jobs.push_back({token, std::move(publish)});
            d->cond.notify_all();
            return true;
        }
        if (!deferral.failed) {
            // QRhi submitted without a fence (or not at all) and waited itself: synchronous from now on.
            qCWarning(lcViewService) << "the view frames' submission was not seen: view frames stay synchronous";
            d->async = false;
        }
    } else {
        rhi->endOffscreenFrame();
    }
    drain();
    *gpuMs = d->readGpuMs(token);
    return false;
}

void OffscreenAsync::drain()
{
    std::unique_lock lock(d->mutex);
    d->doneCond.wait(lock, [this] { return d->jobs.empty(); });
}

void OffscreenAsync::shutdown()
{
    if (d->thread.joinable()) {
        {
            std::lock_guard lock(d->mutex);
            d->stop = true;
            d->cond.notify_all();
        }
        d->thread.join(); // publishes what is still queued first
    }
    if (d->hooked) {
        // The table keeps pointing at the hooks (they forward to the real functions); the
        // registry entry goes so that a later device with the same handles is not confused.
        std::lock_guard lock(g_realMutex);
        for (auto it = g_real.begin(); it != g_real.end(); ++it)
            if (it->dev == d->real.dev && it->queue == d->real.queue) {
                g_real.erase(it);
                break;
            }
    }
    if (d->df) {
        for (D::Token &t : d->tokens)
            if (t.fence)
                d->df->vkDestroyFence(d->dev, t.fence, nullptr);
        if (d->pool)
            d->df->vkDestroyQueryPool(d->dev, d->pool, nullptr);
    }
    d->tokens = {};
    d->pool = VK_NULL_HANDLE;
    d->df = nullptr;
    d->async = false;
}

#else // !QT_CONFIG(vulkan)

struct OffscreenAsync::D {};
OffscreenAsync::OffscreenAsync() : d(std::make_unique<D>()) {}
OffscreenAsync::~OffscreenAsync() = default;
bool OffscreenAsync::init(QRhi *, QString *why)
{
    *why = QStringLiteral("no Vulkan");
    return false;
}
bool OffscreenAsync::asyncAvailable() const { return false; }
int OffscreenAsync::prepareFrame() { return 0; }
void OffscreenAsync::beginTimestamps(QRhiCommandBuffer *, int) {}
void OffscreenAsync::endTimestamps(QRhiCommandBuffer *, int) {}
bool OffscreenAsync::endFrame(QRhi *rhi, int, bool, std::function<void(double)>, double *gpuMs)
{
    rhi->endOffscreenFrame();
    *gpuMs = 0;
    return false;
}
void OffscreenAsync::drain() {}
void OffscreenAsync::shutdown() {}

#endif

} // namespace obc::viewservice
