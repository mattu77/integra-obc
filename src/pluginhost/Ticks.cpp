#include "Ticks.h"

#include <atomic>

namespace obc::pluginhost {

namespace {

struct Calibration {
    uint64_t t0 = ticks();
    std::chrono::steady_clock::time_point c0 = std::chrono::steady_clock::now();
    std::atomic<double> rate{0};
};

Calibration &calibration()
{
    static Calibration c;
    return c;
}

} // namespace

double ticksPerNs()
{
    Calibration &c = calibration();
    const double r = c.rate.load(std::memory_order_relaxed);
    if (r > 0)
        return r;
    const auto now = std::chrono::steady_clock::now();
    const double ns = double(std::chrono::duration_cast<std::chrono::nanoseconds>(now - c.c0).count());
    if (ns < 50e6)
        return 1.0;
    const double rate = double(ticks() - c.t0) / ns;
    c.rate.store(rate > 0 ? rate : 1.0, std::memory_order_relaxed);
    return rate > 0 ? rate : 1.0;
}

} // namespace obc::pluginhost
