// Thread priorities and placement of the program channel (specs/output/
// timing.md OT§2.3): SCHED_FIFO for the render thread where the limits allow
// it, nice values otherwise, and the GPU's NUMA node for the real-time threads.
// Windows: MMCSS for the render thread, thread priorities for the rest, the same NUMA placement.
#pragma once

#include <QString>

namespace obc::program {

enum class ThreadRole {
    Render,      // SCHED_FIFO 10, else nice −10
    Interpreter, // nice −5
    Io,          // normal
    Worker,      // nice +5
    Background,  // stats, log writer: nice +10
};

// Applies the role to the calling thread; returns what was obtained (logged by the caller).
QString applyThreadRole(ThreadRole role);
// Pins the calling thread to the CPUs of the GPU's NUMA node (the first DRM
// render node's device; on Windows the first display adapter reporting a node); returns a description or an empty string when not applicable.
QString pinToGpuNode();

} // namespace obc::program
