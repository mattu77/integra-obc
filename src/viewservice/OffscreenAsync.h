// Asynchronous completion of the view render thread's QRhi offscreen frames
// (SV§2.4, §4.1). QRhi's Vulkan endOffscreenFrame() submits the frame and then
// waits for the GPU, so the CPU recording of view frame N+1 cannot start before
// the GPU finished frame N. This class lets such a frame's submission signal a
// fence of its own instead (QRhi's wait on its fence becomes a no-op for that
// one submission) and a completion thread waits on that fence, reads the
// frame's GPU timestamps and then runs the frame's publish step (FRAME_READY:
// "sent after the GPU finished the frame", CPU-signalled completion as in
// SV§4.1). At most two frames are in flight: QRhi's offscreen frames rotate
// over its two frame slots, and a slot is entered only after the frame that
// used it before completed (what QRhi's swapchain frames guarantee too).
//
// The interception patches the three entries vkQueueSubmit, vkWaitForFences and
// vkResetFences of the QVulkanDeviceFunctions table of the render thread's own
// VkDevice (Qt private API) and is active only on the render thread while one
// deferred endOffscreenFrame() runs. If the submission is not seen (a Qt whose
// endOffscreenFrame works differently), the frame was completed by QRhi's own
// wait and the class falls back to synchronous frames for good.
// Qt 6.12 also waits on a slot's fence on entering the slot again: that fence was
// replaced and stays unsignalled, so the hooks answer such waits at once.
#pragma once

#include <QString>

#include <functional>
#include <memory>

class QRhi;
class QRhiCommandBuffer;

namespace obc::viewservice {

class OffscreenAsync
{
public:
    OffscreenAsync();
    ~OffscreenAsync();

    // Render thread, once after QRhi creation (Vulkan only). False: frames stay synchronous
    // (timestamps still work when the pool could be made).
    bool init(QRhi *rhi, QString *why);
    // Whether frames can be deferred.
    bool asyncAvailable() const;

    // Render thread, before beginOffscreenFrame(): waits until a frame slot is free
    // (at most one other frame in flight) and returns the token of the new frame.
    int prepareFrame();
    // Right after beginOffscreenFrame() / right before endOffscreenFrame(): the frame's GPU
    // timestamps (no-ops without a query pool).
    void beginTimestamps(QRhiCommandBuffer *cb, int token);
    void endTimestamps(QRhiCommandBuffer *cb, int token);

    // Ends the frame. With `defer`, the frame completes asynchronously: `publish(gpuMs)`
    // runs on the completion thread once its GPU work finished and true is returned.
    // Otherwise (or when deferring did not take) the frame is complete on return, every
    // earlier deferred frame has been published, `*gpuMs` holds its GPU time and false
    // is returned (the caller publishes).
    bool endFrame(QRhi *rhi, int token, bool defer, std::function<void(double gpuMs)> publish, double *gpuMs);

    // Waits until every deferred frame was published (call after QRhi::finish() and
    // before resources the frames use are destroyed or replaced).
    void drain();
    // Stops the completion thread (after drain); before the QRhi is destroyed.
    void shutdown();

private:
    struct D;
    std::unique_ptr<D> d;
};

} // namespace obc::viewservice
