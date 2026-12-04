// The program clock (specs/output/timing.md OT§1, §3, §4.3): exact tick times
// from a rational rate (integer nanoseconds, no accumulated drift), the
// internal clock's wait (sleep to T_k − 300 µs, then spin), the skip rule for
// an overloaded render thread, and the window clock's PLL. Time sources are
// injectable so the rules are unit-testable without sleeping.
#pragma once

#include "VideoFormat.h"

#include <QtGlobal>

#include <functional>

namespace obc::program {

// The monotonic clock in nanoseconds, the one std::chrono::steady_clock uses
// (CLOCK_MONOTONIC on Linux, CLOCK_UPTIME_RAW on macOS), so it matches
// native::steadyNowNs() and the director clocks.
qint64 monotonicNs();
// Sleeps until the absolute monotonic time (a high-resolution waitable timer on Windows, clock_nanosleep TIMER_ABSTIME on Linux).
void sleepUntilNs(qint64 t);

// T_k = T_0 + k / R, exactly (OT§1).
class TickTimeline
{
public:
    TickTimeline() = default;
    TickTimeline(Rational rate, qint64 t0Ns, qint64 k0 = 0) : m_rate(rate), m_t0(t0Ns), m_k0(k0) {}
    Rational rate() const { return m_rate; }
    // The ideal time of tick k (floor to the nanosecond).
    qint64 timeOf(qint64 k) const;
    // The last tick whose time is ≤ t.
    qint64 tickAt(qint64 t) const;
    qint64 origin() const { return m_t0; }
    qint64 originTick() const { return m_k0; }

private:
    Rational m_rate{60, 1};
    qint64 m_t0 = 0;
    qint64 m_k0 = 0; // the tick number at m_t0 (a re-anchored timeline continues the count)
};

// The internal clock (OT§3.2 "internal").
class InternalClock
{
public:
    struct Tick {
        qint64 tick = 0;     // k
        qint64 tickNs = 0;   // T_k
        qint64 wakeNs = 0;   // when the wait returned
        qint64 skipped = 0;  // ticks skipped to catch up (dropped program frames, OT§4.3)
    };

    explicit InternalClock(Rational rate);
    // Test hooks: the time source and the sleep.
    void setTimeSource(std::function<qint64()> now, std::function<void(qint64 untilNs)> sleepUntil);
    // Spin window before the tick (default 300 µs, OT§2.2).
    void setSpinNs(qint64 ns) { m_spinNs = ns; }

    // Starts the timeline: the first tick is `firstTick` at `startNs` (default: now).
    void start(qint64 firstTick = 0, qint64 startNs = -1);
    // Waits for the next tick. If the caller is more than one period late,
    // the ticks it cannot catch up are skipped (counted) and the current one returned.
    Tick next();
    // Continues the tick count from another source without a jump (OT§3.2 "Switching").
    void continueFrom(qint64 lastTick, qint64 nowNs);
    const TickTimeline &timeline() const { return m_line; }
    qint64 periodNs() const;

private:
    TickTimeline m_line;
    qint64 m_next = 0; // the tick to wait for
    qint64 m_spinNs = 300'000;
    std::function<qint64()> m_now;
    std::function<void(qint64)> m_sleep;
};

// The window clock's PLL (OT§3.2 "window"): ticks follow the swapchain's
// vblank-paced frame starts; the period estimate is an exponential average of
// the measured intervals and the phase is corrected by at most 1 % of a period
// per tick, so one late wake-up does not shift every later tick.
class PllClock
{
public:
    explicit PllClock(Rational nominal);
    // A frame start measured at `nowNs`; returns T_k for this tick (k = previous + 1,
    // or more when vblanks were missed: `*skipped` > 0).
    qint64 onFrame(qint64 nowNs, qint64 *tick, qint64 *skipped);
    void reset(qint64 tick, qint64 nowNs);
    double periodNs() const { return m_period; }
    // The measured refresh (Hz): the mean frame-start interval after the first
    // 60 (settling) ticks without missed vblanks; 0 before.
    double measuredHz() const;
    int samples() const { return m_samples; }

private:
    double m_nominal;
    double m_period;
    double m_phase = 0;   // T_k of the last tick
    qint64 m_tick = -1;
    int m_samples = 0;
    qint64 m_firstNs = 0, m_lastNs = 0; // the measurement window (raw frame starts)
    qint64 m_firstTick = 0, m_lastTick = 0;
};

} // namespace obc::program
