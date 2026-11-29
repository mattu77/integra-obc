// The program clock and pacing rules (specs/output/timing.md OT§1, §3, §4.3):
// exact tick times without drift, the internal clock's wait and skip rule
// with a simulated time source, the window clock's PLL, the video format
// table, the statistics. No GPU.
#include "program/ProgramClock.h"
#include "program/ProgramStats.h"
#include "program/VideoFormat.h"

#include <QTest>

using namespace obc::program;

class TestProgramClock : public QObject
{
    Q_OBJECT
private slots:
    void formats()
    {
        const auto i50 = VideoFormat::fromId(QStringLiteral("1080I_5000_SMPTE274"));
        QVERIFY(i50);
        QVERIFY(i50->interlaced);
        QCOMPARE(i50->clockRate, (Rational{50, 1})); // field rate (OT§3.4)
        QCOMPARE(i50->frameRate, (Rational{25, 1}));
        const auto p5994 = VideoFormat::fromId(QStringLiteral("1080P_5994_SMPTE424M"));
        QVERIFY(p5994);
        QCOMPARE(p5994->clockRate, (Rational{60000, 1001}));
        QCOMPARE(p5994->periodNs(), qint64(16683333));
        const auto full = VideoFormat::fromId(QStringLiteral("FULLSCREEN 59.940000"), QSize(2560, 1440));
        QVERIFY(full);
        QCOMPARE(full->size, QSize(2560, 1440));
        QCOMPARE(full->clockRate, (Rational{60000, 1001}));
        QVERIFY(!VideoFormat::fromId(QStringLiteral("1080P_6100")));
        // 26 rows of formats.json (O5§8) + 5 low-rate 1080p (config-output-formats.md §1.5) + FULLSCREEN + USER_DEFINED.
        QCOMPARE(VideoFormat::knownIds().size(), 33);
        const auto user = VideoFormat::fromId(QStringLiteral("user_defined 1000 500 25 10 -4"));
        QVERIFY(user);
        QCOMPARE(user->size, QSize(1000, 500));
        QCOMPARE(user->clockRate, (Rational{25, 1}));
        QCOMPARE(user->offset, QPoint(10, -4));
        QCOMPARE(user->keyword(), QStringLiteral("USER_DEFINED"));
        QCOMPARE(user->id, QStringLiteral("USER_DEFINED 1000 500 25.00 10 -4"));
        QVERIFY(!VideoFormat::fromId(QStringLiteral("USER_DEFINED 1000 500")));
        QCOMPARE(VideoFormat::fromId(QStringLiteral("FULLSCREEN"), QSize(800, 600))->clockRate, (Rational{50, 1}));
    }

    // OT§1: T_k = T_0 + k / R with a carried remainder: no drift after a day.
    void timelineExact()
    {
        const TickTimeline t({60000, 1001}, 1000);
        QCOMPARE(t.timeOf(0), qint64(1000));
        QCOMPARE(t.timeOf(1), qint64(1000 + 16683333));
        QCOMPARE(t.timeOf(3), qint64(1000 + 50050000)); // 3 × 1001/60000 s exactly
        const qint64 day = 60000LL * 60 * 60 * 24 / 1001;
        QCOMPARE(t.timeOf(60000) - t.timeOf(0), qint64(1001) * 1'000'000'000);
        for (qint64 k : {qint64(0), qint64(1), qint64(59), qint64(1000), day, day * 7}) {
            QCOMPARE(t.tickAt(t.timeOf(k)), k);
            QCOMPARE(t.tickAt(t.timeOf(k + 1) - 1), k);
        }
        // Consecutive intervals differ by at most 1 ns (16683333 / 16683334).
        for (qint64 k = 0; k < 2000; ++k) {
            const qint64 d = t.timeOf(k + 1) - t.timeOf(k);
            QVERIFY(d == 16683333 || d == 16683334);
        }
        const TickTimeline r50({50, 1}, 0, 100);
        QCOMPARE(r50.timeOf(100), qint64(0));
        QCOMPARE(r50.timeOf(150), qint64(1'000'000'000));
        QCOMPARE(r50.tickAt(-1), qint64(99));
    }

    // The internal clock with a simulated time source: waits to T_k, sleeps
    // until T_k − spin and spins the rest, and skips ticks it cannot catch up.
    void internalClockWaitAndSkip()
    {
        qint64 now = 0;
        QList<qint64> sleeps;
        InternalClock c({60, 1});
        c.setTimeSource([&] { return now += 1000; }, [&](qint64 until) {
            sleeps << until;
            now = until;
        });
        c.start(0, 0);
        InternalClock::Tick t = c.next();
        QCOMPARE(t.tick, qint64(0));
        QCOMPARE(t.skipped, qint64(0));
        t = c.next();
        QCOMPARE(t.tick, qint64(1));
        QCOMPARE(t.tickNs, qint64(16666666));
        QVERIFY(t.wakeNs >= t.tickNs);
        QVERIFY(t.wakeNs - t.tickNs < 5000);
        QCOMPARE(sleeps.last(), qint64(16666666 - 300000)); // OT§2.2: sleep to T_k − 300 µs, then spin
        // Late by less than one period: the tick is delivered late, nothing skipped.
        now = c.timeline().timeOf(2) + 10'000'000;
        t = c.next();
        QCOMPARE(t.tick, qint64(2));
        QCOMPARE(t.skipped, qint64(0));
        // More than one period behind (a 100 ms stall): skip to the current period (OT§4.3).
        now = c.timeline().timeOf(3) + 100'000'000;
        t = c.next();
        QCOMPARE(t.tick, qint64(9)); // T_9 = 150 ms ≤ 150.0 ms + ε < T_10
        QCOMPARE(t.skipped, qint64(6));
        // Continuing from another source keeps the count (OT§3.2 "Switching").
        c.continueFrom(41, now);
        t = c.next();
        QCOMPARE(t.tick, qint64(42));
    }

    // The real clock: pacing accuracy of the sleep + spin (loose bounds, CI-safe).
    void internalClockRealTime()
    {
        InternalClock c({100, 1});
        c.start();
        qint64 worst = 0;
        for (int i = 0; i < 50; ++i) {
            const InternalClock::Tick t = c.next();
            worst = std::max(worst, t.wakeNs - t.tickNs);
            QVERIFY(t.wakeNs >= t.tickNs);
        }
        qInfo("internal clock at 100 Hz: worst wake-up %.3f ms after T_k", worst / 1e6);
        QVERIFY(worst < 5'000'000);
    }

    // The window clock's PLL: follows a 59.95 Hz display; one late wake-up does
    // not shift the later ticks; missed vblanks count as skipped ticks.
    void pll()
    {
        PllClock p({60000, 1001});
        const double period = 1e9 / 59.95;
        qint64 tick = 0, skipped = 0;
        qint64 tk = 0;
        double t = 1e9;
        for (int i = 0; i < 400; ++i) {
            const qint64 jitter = (i % 7) * 20000 - 60000; // ±60 µs
            tk = p.onFrame(qint64(t) + jitter, &tick, &skipped);
            QCOMPARE(skipped, qint64(0));
            t += period;
        }
        QCOMPARE(tick, qint64(399));
        QVERIFY2(std::fabs(p.measuredHz() - 59.95) < 0.01, qPrintable(QString::number(p.measuredHz(), 'f', 4)));
        QVERIFY(std::fabs(double(tk) - (t - period)) < 0.02 * period);
        // A wake-up 3 ms late moves T_k by at most 1 % of a period.
        const qint64 before = p.onFrame(qint64(t) + 3'000'000, &tick, &skipped);
        QVERIFY(std::fabs(double(before) - t) <= 0.0101 * period);
        t += period;
        // Two vblanks missed.
        p.onFrame(qint64(t + 2 * period), &tick, &skipped);
        QCOMPARE(skipped, qint64(2));
    }

    void metrics()
    {
        QList<TickRecord> recs;
        for (int i = 0; i < 100; ++i) {
            TickRecord r;
            r.tick = i;
            r.wakeNs = qint64(i) * 16'666'667;
            r.completeNs = r.wakeNs + 2'000'000 + (i == 50 ? 10'000'000 : 0);
            r.cpuNs = 1'000'000;
            r.skipped = i == 70 ? 2 : 0;
            recs << r;
        }
        const RunMetrics m = RunMetrics::of(recs, 16.667);
        QCOMPARE(m.frames, qint64(100));
        QCOMPARE(m.dropped, qint64(2));
        QVERIFY(std::fabs(m.interval.p50 - 16.667) < 0.01);
        QVERIFY(std::fabs(m.interval.max - 26.667) < 0.01);
        QVERIFY(std::fabs(m.cpu.p99 - 1.0) < 1e-9);
        StatsRing ring(64);
        quint64 cursor = 0;
        for (const TickRecord &r : recs)
            ring.push(r);
        const QList<TickRecord> back = ring.readSince(&cursor);
        QCOMPARE(cursor, quint64(100));
        QVERIFY(back.size() <= 64 && back.size() >= 50);
        QCOMPARE(back.last().tick, qint64(99));
    }
};

QTEST_GUILESS_MAIN(TestProgramClock)
#include "tst_program_clock.moc"
