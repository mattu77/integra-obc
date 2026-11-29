// Windows: the POSIX names of the frame-sharing paths, over file mappings. The
// descriptors are NT handles (ViewSocketWin.cpp); close them with closeShared().
#pragma once

#include "ViewProtocol.h"

#include <cstddef>
#include <sys/types.h>

#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED (reinterpret_cast<void *>(-1))

inline void *mmap(void *, size_t size, int prot, int, int handle, long long)
{
    void *p = obc::viewchannel::winMapShared(handle, size, prot & PROT_WRITE);
    return p ? p : MAP_FAILED;
}
inline int munmap(void *p, size_t)
{
    obc::viewchannel::winUnmapShared(p);
    return 0;
}
inline unsigned getuid()
{
    return 0;
}
