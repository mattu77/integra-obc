// Measurement of the program channel (specs/output/timing.md OT§8): one
// record per tick written by the render thread into a lock-free ring, read by
// the statistics thread / the benchmark, and the derived metrics of OT§8.2.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <atomic>
#include <vector>

namespace obc::program {

struct TickRecord {
    qint64 tick = 0;          // k
    qint64 tickNs = 0;        // T_k
    qint64 wakeNs = 0;        // the clock wait returned
    qint64 takeNs = 0;        // journal take done
    qint64 evalEndNs = 0;     // layers evaluated
    qint64 recordEndNs = 0;   // commands recorded (program frame + outputs)
    qint64 completeNs = 0;    // the program frame's GPU work completed (offscreen) or was submitted+presented (window master)
    qint64 cpuNs = 0;         // render-thread CPU time of this frame (thread CPU clock)
    qint64 presentWaitNs = 0; // time inside the host window's beginFrame + endFrame (image acquire, present)
    double gpuMs = 0;         // GPU time (timestamps; of an earlier frame when pipelined)
    quint64 transaction = 0;  // the highest journal transaction the frame contains
    int skipped = 0;          // ticks skipped before this one (dropped program frames)
    bool logicLate = false;   // the logic tick of this frame was not committed in time (OT§3.3)
    bool late = false;        // completed after T_{k+1} + 1/R
    bool journalBusy = false; // the journal was being published at take time (taken next frame)
    int layersRendered = 0;   // scene passes recorded
    int adopted = 0;          // layers that showed a new scene for the first time in this frame (QUESTIONS O-I9)
};

// Single producer (render thread), single consumer.
class StatsRing
{
public:
    explicit StatsRing(int capacity = 1 << 15);
    void push(const TickRecord &r);
    // Records written since `*cursor` (advanced); older ones overwritten are skipped.
    QList<TickRecord> readSince(quint64 *cursor) const;
    quint64 written() const { return m_written.load(std::memory_order_acquire); }

private:
    std::vector<TickRecord> m_slots;
    std::atomic<quint64> m_written{0};
};

// Percentiles over a list (nearest rank).
struct Distribution {
    double p50 = 0, p95 = 0, p99 = 0, max = 0, mean = 0;
    int count = 0;
    static Distribution of(QList<double> values);
    QJsonObject toJson() const;
    QString toString(int decimals = 2) const;
};

// The OT§8.2 metrics of a run of records.
struct RunMetrics {
    qint64 frames = 0;
    qint64 dropped = 0;     // skipped ticks
    qint64 late = 0;
    qint64 logicLate = 0;
    qint64 journalBusy = 0;
    double seconds = 0;
    double fps = 0;
    Distribution interval;  // completion-to-completion, ms
    Distribution wake;      // wake-to-wake, ms
    Distribution cpu;       // render-thread CPU per frame, ms
    Distribution gpu;       // GPU per frame, ms
    Distribution work;      // wake → complete, ms (wall time of a frame's work)
    Distribution present;   // beginFrame + endFrame of the host window, ms
    static RunMetrics of(const QList<TickRecord> &records, double periodMs);
    QJsonObject toJson() const;
    QString summary() const;
};

} // namespace obc::program
