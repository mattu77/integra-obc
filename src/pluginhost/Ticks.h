// A cheap clock for the host's per-callback time checks (SK§7.4.5): the CPU's
// time-stamp counter where it is constant (x86-64 rdtsc, arm64 cntvct), else
// steady_clock. clock_gettime is a system call on machines whose kernel does
// not trust the TSC (lizard: HPET, ~1 µs per read), too slow for every callback.
#pragma once

#include <chrono>
#include <cstdint>

#if defined(__x86_64__) || defined(_M_X64)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#endif

namespace obc::pluginhost {

inline uint64_t ticks()
{
#if defined(__x86_64__) || defined(_M_X64)
    return __rdtsc();
#elif defined(__aarch64__)
    uint64_t v;
    asm volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

// Ticks per nanosecond, calibrated against steady_clock over the first 50 ms of
// use (1 tick per ns until then: a conservative over-estimate of time).
double ticksPerNs();

} // namespace obc::pluginhost
