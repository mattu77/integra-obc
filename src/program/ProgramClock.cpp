#include "ProgramClock.h"

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <ctime>

#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obc::program {

qint64 monotonicNs()
{
#ifdef __APPLE__
    // The director clocks run on steady_clock (native::steadyNowNs()), which is
    // CLOCK_UPTIME_RAW on macOS: it stops while the Mac sleeps, CLOCK_MONOTONIC does
    // not. After a sleep the two differ by its length, and the program evaluated
    // every director that far ahead (the picture stood still).
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#else
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return qint64(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
#endif
}

void sleepUntilNs(qint64 t)
{
#if defined(__linux__)
    timespec ts;
    ts.tv_sec = time_t(t / 1'000'000'000);
    ts.tv_nsec = long(t % 1'000'000'000);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
    }
#elif defined(_WIN32)
    // A plain sleep ends on the 15.6 ms scheduler tick, far too coarse for a field of 20 ms.
    const qint64 d = t - monotonicNs();
    if (d <= 0)
        return;
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002 // Windows 10 1803
#endif
    struct Timer {
        HANDLE h = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        ~Timer()
        {
            if (h)
                ::CloseHandle(h);
        }
    };
    thread_local Timer timer;
    LARGE_INTEGER due;
    due.QuadPart = -std::max<qint64>(1, d / 100); // relative, in 100 ns
    if (timer.h && ::SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE))
        ::WaitForSingleObject(timer.h, INFINITE);
    else
        std::this_thread::sleep_for(std::chrono::nanoseconds(d));
#else
    const qint64 d = t - monotonicNs();
    if (d > 0)
        std::this_thread::sleep_for(std::chrono::nanoseconds(d));
#endif
}

qint64 TickTimeline::timeOf(qint64 k) const
{
    // t0 + (k − k0) · den · 1e9 / num, in 128-bit (no rounding drift, OT§1).
    const __int128 dk = __int128(k - m_k0);
    __int128 n = dk * __int128(m_rate.den) * 1'000'000'000;
    __int128 q = n / m_rate.num;
    if (n % m_rate.num != 0 && n < 0)
        --q; // floor
    return m_t0 + qint64(q);
}

qint64 TickTimeline::tickAt(qint64 t) const
{
    const __int128 dt = __int128(t - m_t0);
    __int128 n = dt * m_rate.num;
    const __int128 d = __int128(m_rate.den) * 1'000'000'000;
    __int128 q = n / d;
    if (n % d != 0 && n < 0)
        --q;
    qint64 k = m_k0 + qint64(q);
    // Guard the rounding of timeOf (floor): the result satisfies timeOf(k) ≤ t < timeOf(k + 1).
    while (timeOf(k + 1) <= t)
        ++k;
    while (timeOf(k) > t)
        --k;
    return k;
}

InternalClock::InternalClock(Rational rate)
    : m_line(rate, monotonicNs())
    , m_now(&monotonicNs)
    , m_sleep(&sleepUntilNs)
{
}

void InternalClock::setTimeSource(std::function<qint64()> now, std::function<void(qint64)> sleepUntil)
{
    m_now = std::move(now);
    m_sleep = std::move(sleepUntil);
}

void InternalClock::start(qint64 firstTick, qint64 startNs)
{
    if (startNs < 0)
        startNs = m_now();
    m_line = TickTimeline(m_line.rate(), startNs, firstTick);
    m_next = firstTick;
}

qint64 InternalClock::periodNs() const
{
    return m_line.timeOf(m_line.originTick() + 1) - m_line.origin();
}

void InternalClock::continueFrom(qint64 lastTick, qint64 nowNs)
{
    // T_{k+1} = now, rounded forward to the next nanosecond: no jump in k.
    m_line = TickTimeline(m_line.rate(), nowNs, lastTick + 1);
    m_next = lastTick + 1;
}

InternalClock::Tick InternalClock::next()
{
    Tick t;
    qint64 k = m_next;
    qint64 tk = m_line.timeOf(k);
    const qint64 period = m_line.timeOf(k + 1) - tk;
    qint64 now = m_now();
    if (now > tk + period) {
        // OT§4.3: more than one period behind → skip to the current period.
        const qint64 cur = m_line.tickAt(now);
        t.skipped = cur - k;
        k = cur;
        tk = m_line.timeOf(k);
    } else if (now < tk) {
        if (tk - now > m_spinNs)
            m_sleep(tk - m_spinNs);
        while ((now = m_now()) < tk) {
            // spin (OT§2.2): the last few hundred microseconds
        }
    }
    t.tick = k;
    t.tickNs = tk;
    t.wakeNs = m_now();
    m_next = k + 1;
    return t;
}

PllClock::PllClock(Rational nominal)
    : m_nominal(1e9 * double(nominal.den) / double(nominal.num))
    , m_period(m_nominal)
{
}

void PllClock::reset(qint64 tick, qint64 nowNs)
{
    m_tick = tick;
    m_phase = double(nowNs);
    m_period = m_nominal;
    m_samples = 0;
    m_firstNs = m_lastNs = 0;
}

double PllClock::measuredHz() const
{
    if (m_lastTick <= m_firstTick || m_lastNs <= m_firstNs)
        return 0;
    return 1e9 * double(m_lastTick - m_firstTick) / double(m_lastNs - m_firstNs);
}

qint64 PllClock::onFrame(qint64 nowNs, qint64 *tick, qint64 *skipped)
{
    *skipped = 0;
    if (m_tick < 0) {
        reset(0, nowNs);
        *tick = 0;
        return nowNs;
    }
    const double predicted = m_phase + m_period;
    const double err = double(nowNs) - predicted;
    // Missed vblanks: the measured start is whole periods later.
    qint64 steps = 1;
    if (err > 0.5 * m_period) {
        steps = 1 + qint64(std::floor(err / m_period + 0.5));
        *skipped = steps - 1;
    }
    const double expected = m_phase + steps * m_period;
    const double e = double(nowNs) - expected;
    if (steps == 1) {
        // Period: exponential average (α = 1/32) of the intervals within 2 %
        // of the estimate (a late wake-up is jitter, not a new period).
        const double measured = double(nowNs) - m_phase;
        if (std::fabs(measured - m_period) < 0.02 * m_period) {
            m_period += (measured - m_period) / 32.0;
            ++m_samples;
        }
    }
    // Phase: corrected by at most 1 % of a period per tick.
    const double lim = 0.01 * m_period;
    m_phase = expected + std::clamp(e, -lim, lim);
    m_tick += steps;
    *tick = m_tick;
    if (m_samples == 60 && !m_firstNs) {
        m_firstNs = nowNs;
        m_firstTick = m_tick;
    }
    if (m_firstNs) {
        m_lastNs = nowNs;
        m_lastTick = m_tick;
    }
    return qint64(std::llround(m_phase));
}

} // namespace obc::program
