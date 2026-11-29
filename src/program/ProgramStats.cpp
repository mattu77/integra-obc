#include "ProgramStats.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace obc::program {

StatsRing::StatsRing(int capacity) : m_slots(size_t(std::max(16, capacity))) {}

void StatsRing::push(const TickRecord &r)
{
    const quint64 n = m_written.load(std::memory_order_relaxed);
    m_slots[size_t(n % m_slots.size())] = r;
    m_written.store(n + 1, std::memory_order_release);
}

QList<TickRecord> StatsRing::readSince(quint64 *cursor) const
{
    QList<TickRecord> out;
    const quint64 end = m_written.load(std::memory_order_acquire);
    quint64 from = *cursor;
    // Keep a margin: the producer may be overwriting the oldest slot right now.
    const quint64 margin = 8;
    if (end > m_slots.size() - margin && from < end - (m_slots.size() - margin))
        from = end - (m_slots.size() - margin);
    out.reserve(qsizetype(end - from));
    for (quint64 i = from; i < end; ++i)
        out.append(m_slots[size_t(i % m_slots.size())]);
    *cursor = end;
    return out;
}

Distribution Distribution::of(QList<double> v)
{
    Distribution d;
    d.count = int(v.size());
    if (v.isEmpty())
        return d;
    std::sort(v.begin(), v.end());
    auto rank = [&](double p) {
        const qsizetype i = std::clamp<qsizetype>(qsizetype(std::ceil(p * double(v.size()))) - 1, 0, v.size() - 1);
        return v[i];
    };
    d.p50 = rank(0.50);
    d.p95 = rank(0.95);
    d.p99 = rank(0.99);
    d.max = v.last();
    double sum = 0;
    for (double x : v)
        sum += x;
    d.mean = sum / double(v.size());
    return d;
}

QJsonObject Distribution::toJson() const
{
    return QJsonObject{{QStringLiteral("p50"), p50}, {QStringLiteral("p95"), p95}, {QStringLiteral("p99"), p99},
                       {QStringLiteral("max"), max}, {QStringLiteral("mean"), mean}, {QStringLiteral("count"), count}};
}

QString Distribution::toString(int decimals) const
{
    return QStringLiteral("p50 %1 p99 %2 max %3").arg(p50, 0, 'f', decimals).arg(p99, 0, 'f', decimals).arg(max, 0, 'f', decimals);
}

RunMetrics RunMetrics::of(const QList<TickRecord> &records, double periodMs)
{
    RunMetrics m;
    QList<double> interval, wake, cpu, gpu, work, present;
    for (qsizetype i = 0; i < records.size(); ++i) {
        const TickRecord &r = records[i];
        ++m.frames;
        m.dropped += r.skipped;
        m.late += r.late ? 1 : 0;
        m.logicLate += r.logicLate ? 1 : 0;
        m.journalBusy += r.journalBusy ? 1 : 0;
        cpu << r.cpuNs / 1e6;
        if (r.gpuMs > 0)
            gpu << r.gpuMs;
        work << (r.completeNs - r.wakeNs) / 1e6;
        present << r.presentWaitNs / 1e6;
        if (i > 0) {
            interval << (r.completeNs - records[i - 1].completeNs) / 1e6;
            wake << (r.wakeNs - records[i - 1].wakeNs) / 1e6;
        }
    }
    if (records.size() > 1) {
        m.seconds = (records.last().completeNs - records.first().completeNs) / 1e9;
        m.fps = m.seconds > 0 ? double(records.size() - 1) / m.seconds : 0;
    }
    Q_UNUSED(periodMs);
    m.interval = Distribution::of(interval);
    m.wake = Distribution::of(wake);
    m.cpu = Distribution::of(cpu);
    m.gpu = Distribution::of(gpu);
    m.work = Distribution::of(work);
    m.present = Distribution::of(present);
    return m;
}

QJsonObject RunMetrics::toJson() const
{
    return QJsonObject{
        {QStringLiteral("frames"), frames},
        {QStringLiteral("droppedProgramFrames"), dropped},
        {QStringLiteral("lateFrames"), late},
        {QStringLiteral("logicLate"), logicLate},
        {QStringLiteral("journalBusy"), journalBusy},
        {QStringLiteral("seconds"), seconds},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("frameIntervalMs"), interval.toJson()},
        {QStringLiteral("wakeIntervalMs"), wake.toJson()},
        {QStringLiteral("renderCpuMs"), cpu.toJson()},
        {QStringLiteral("gpuMs"), gpu.toJson()},
        {QStringLiteral("frameWorkMs"), work.toJson()},
        {QStringLiteral("presentWaitMs"), present.toJson()},
    };
}

QString RunMetrics::summary() const
{
    return QStringLiteral("fps %1, interval %2 ms, dropped %3, late %4, logicLate %5, cpu %6 ms, gpu %7 ms")
        .arg(fps, 0, 'f', 3)
        .arg(interval.toString())
        .arg(dropped)
        .arg(late)
        .arg(logicLate)
        .arg(cpu.toString())
        .arg(gpu.toString());
}

} // namespace obc::program
