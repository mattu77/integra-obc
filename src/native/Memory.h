// Real-time memory policy (VR§6, gate A11): the calling thread and the
// threads it creates later allocate node-locally with an explicit policy,
// which keeps the kernel's automatic NUMA balancing from unmapping the
// interpreter's pages. Call first thing in main(). No-op off Linux.
#pragma once

namespace obc::native {

void preferLocalMemory();

} // namespace obc::native
