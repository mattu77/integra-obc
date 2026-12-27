// The simulation core of the Modern Particle System (plugins/common/particles,
// specs/plugins/particles.md PRT§1.6, §8 items 3, 5–10, 14): emission and pool, determinism,
// the emitters, kinematics, curve strings, tiles, depth sort, references, and the CPU budget.
#include <ParticleSystemCore.h>
#include <ParticleRandom.h>

#include <QtTest>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

using namespace obc::prt;

namespace {

constexpr double Dt = 1.0 / 50.0;

int idx(const char *name)
{
    const int i = paramIndex(name);
    if (i < 0)
        qFatal("unknown parameter %s", name);
    return i;
}

void set(Simulator &s, const char *name, double v) { QVERIFY(s.set(idx(name), v)); }
void setText(Simulator &s, const char *name, const char *v) { QVERIFY(s.setText(idx(name), v)); }

// A small persistent worker pool for the parallel path.
class Pool
{
public:
    explicit Pool(unsigned threads)
    {
        for (unsigned i = 0; i < threads; ++i)
            m_threads.emplace_back([this] { work(); });
    }
    ~Pool()
    {
        {
            std::lock_guard<std::mutex> l(m_m);
            m_quit = true;
        }
        m_cv.notify_all();
        for (std::thread &t : m_threads)
            t.join();
    }
    void run(unsigned tasks, TaskRef fn)
    {
        {
            std::lock_guard<std::mutex> l(m_m);
            m_fn = fn;
            m_tasks = tasks;
            m_next = 0;
            m_done = 0;
            ++m_generation;
        }
        m_cv.notify_all();
        drain();
        std::unique_lock<std::mutex> l(m_m);
        m_doneCv.wait(l, [&] { return m_done == m_tasks; });
    }

private:
    void drain()
    {
        for (;;) {
            const unsigned t = m_next.fetch_add(1);
            if (t >= m_tasks)
                return;
            m_fn(t);
            if (m_done.fetch_add(1) + 1 == m_tasks) {
                std::lock_guard<std::mutex> l(m_m);
                m_doneCv.notify_all();
            }
        }
    }
    void work()
    {
        uint64_t seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(m_m);
                m_cv.wait(l, [&] { return m_quit || m_generation != seen; });
                if (m_quit)
                    return;
                seen = m_generation;
            }
            drain();
        }
    }

    std::vector<std::thread> m_threads;
    std::mutex m_m;
    std::condition_variable m_cv, m_doneCv;
    TaskRef m_fn{nullptr, nullptr};
    std::atomic<unsigned> m_next{0}, m_done{0};
    unsigned m_tasks = 0;
    uint64_t m_generation = 0;
    bool m_quit = false;
};

bool samePool(const Simulator &a, const Simulator &b)
{
    if (a.alive() != b.alive())
        return false;
    for (uint32_t i = 0; i < a.alive(); ++i) {
        const Simulator::Particle p = a.particle(i), q = b.particle(i);
        if (std::memcmp(&p, &q, sizeof p) != 0)
            return false;
    }
    return true;
}

// A simulator with one-instant births at the emitter (burst, age 0) and no motion.
void still(Simulator &s, int limitIndex)
{
    s.model().burstAgeZero = true;
    set(s, "number_of_particles", limitIndex);
    set(s, "burst", 1);
    set(s, "initial_speed", 0);
    set(s, "life_time", 1000);
}

} // namespace

class TestParticlesCore : public QObject
{
    Q_OBJECT

private slots:
    void table();
    void continuousCounts();
    void limitClamp();
    void burstMode();
    void lifetimeSpread();
    void determinism();
    void emitterSphere_data();
    void emitterSphere();
    void emitterCube_data();
    void emitterCube();
    void emitterFace();
    void kinematics();
    void measuredModern_data();
    void measuredModern();
    void lifeTables();
    void dragWindRotation();
    void curves();
    void curvesMalformed();
    void gradient();
    void tilesOverLife();
    void depthSort();
    void references();
    void pauseReset();
    void parallelMatchesSerial();
    void perf();
};

void TestParticlesCore::table()
{
    // Descriptor order and the kinds of PRT§2.12.
    QCOMPARE(ParamCount, 58);
    QCOMPARE(QString(kParams[0].name), QString("emission_rate"));
    QCOMPARE(QString(kParams[57].name), QString("alphamask_threshold"));
    for (int i = 0; i < ParamCount; ++i)
        QCOMPARE(paramIndex(kParams[i].name), i);
    QCOMPARE(paramIndex("nope"), -1);
    int pushes = 0, strings = 0;
    for (const ParamSpec &s : kParams) {
        pushes += s.kind == ParamKind::PushButton;
        strings += s.kind == ParamKind::String;
    }
    QCOMPARE(pushes, 5);
    QCOMPARE(strings, 9);
    // Defaults of the table equal the defaults of Params.
    Params fresh, viaTable;
    for (int i = 0; i < ParamCount; ++i) {
        const ParamSpec &s = kParams[i];
        if (s.setNumber)
            QVERIFY(setParam(viaTable, i, s.defaultValue));
        else if (s.setText)
            QVERIFY(setParamText(viaTable, i, s.defaultText));
    }
    QCOMPARE(viaTable.emissionRate, fresh.emissionRate);
    QCOMPARE(viaTable.numberOfParticles, fresh.numberOfParticles);
    QCOMPARE(int(viaTable.emitterType), int(fresh.emitterType));
    QCOMPARE(int(viaTable.reference), int(fresh.reference));
    QCOMPARE(viaTable.polarRange, fresh.polarRange);
    QCOMPARE(viaTable.sizeScaleY, fresh.sizeScaleY);
    QCOMPARE(viaTable.sortParticles, fresh.sortParticles);
    QCOMPARE(viaTable.alphaCurveText, fresh.alphaCurveText);
    QCOMPARE(viaTable.alphaMaskThreshold, fresh.alphaMaskThreshold);
    // Clamps: FLOAT to the range, INT truncates, RADIO past the end → last, BOOL ≠ 1 → 0.
    Params p;
    QVERIFY(setParam(p, idx("air_resistance"), 250));
    QCOMPARE(p.airResistance, 100.0);
    QVERIFY(setParam(p, idx("texture_horizontal_tiles"), 7.9));
    QCOMPARE(p.tilesH, 7);
    QVERIFY(setParam(p, idx("number_of_particles"), 99));
    QCOMPARE(p.numberOfParticles, 10);
    QVERIFY(setParam(p, idx("emitter_type"), -3));
    QCOMPARE(int(p.emitterType), 0);
    QVERIFY(setParam(p, idx("burst"), 2));
    QCOMPARE(p.burst, false);
    QVERIFY(setParam(p, idx("burst"), 1));
    QCOMPARE(p.burst, true);
    QVERIFY(setParam(p, idx("sphere_radius"), 0));
    QCOMPARE(p.sphereRadius, 0.1);
    QVERIFY(!setParam(p, idx("color"), 1));          // a string
    QVERIFY(!setParamText(p, idx("gravity"), "1"));  // a number
    QVERIFY(!setParam(p, idx("gravity"), std::nan("")));
    QVERIFY(!setParam(p, -1, 0));
    QVERIFY(!setParam(p, ParamCount, 0));
    QVERIFY(setParamText(p, idx("texture"), "IMAGE*/x/y"));
    QCOMPARE(p.texture, std::string("IMAGE*/x/y"));
}

void TestParticlesCore::continuousCounts()
{
    // PRT§8.5: rate 40, life 3, limit 1024 → alive = floor(40·k/50) up to 120.
    Simulator s;
    for (int k = 1; k <= 151; ++k) {
        s.step(Dt);
        QCOMPARE(s.alive(), uint32_t(std::floor(40.0 * k / 50.0 + 1e-9)));
    }
    for (int k = 152; k <= 600; ++k) {
        s.step(Dt);
        QVERIFY2(s.alive() >= 119 && s.alive() <= 121, qPrintable(QString::number(s.alive())));
    }
    // Fractional rates: 0.5 per second → one particle every 2 s.
    Simulator f;
    set(f, "emission_rate", 0.5);
    set(f, "life_time", 100);
    f.simulate(Dt, 500, Affine{}); // 10 s
    QCOMPARE(f.alive(), 5u);
    // [V] All births of a step: age 0 at the spawn point (PRT§1.6.1, §11.4).
    Simulator h;
    set(h, "emission_rate", 1000);
    set(h, "number_of_particles", 10);
    set(h, "emitter_type", 2);
    h.step(Dt);
    QCOMPARE(h.alive(), 20u);
    for (uint32_t i = 0; i < h.alive(); ++i) {
        QCOMPARE(h.particle(i).age, 0.0f);
        QCOMPARE(h.particle(i).position[1], 0.0f);
    }
    // The optional sub-step spawning of Model: ages spread over the step, oldest first.
    Simulator ss;
    ss.model().subStepBirths = true;
    set(ss, "emission_rate", 1000);
    set(ss, "number_of_particles", 10);
    ss.step(Dt);
    QCOMPARE(ss.alive(), 20u);
    for (uint32_t i = 0; i < ss.alive(); ++i) {
        const float age = ss.particle(i).age;
        QVERIFY(age >= 0 && age <= float(Dt) + 1e-7f);
        if (i)
            QVERIFY(age < ss.particle(i - 1).age);
    }
    QVERIFY(std::abs(ss.particle(0).age - float(Dt - 1.0 / 1000)) < 1e-6f); // first crossing
}

void TestParticlesCore::limitClamp()
{
    // PRT§8.5: limit 128 with rate 1000 → never above 128, excess dropped.
    Simulator s;
    set(s, "number_of_particles", 1);
    set(s, "emission_rate", 1000);
    QCOMPARE(s.capacity(), 128u);
    for (int k = 1; k <= 300; ++k) {
        s.step(Dt);
        QVERIFY(s.alive() <= 128);
        if (k <= 6)
            QCOMPARE(s.alive(), uint32_t(20 * k));
        if (k >= 7 && k < 150)
            QCOMPARE(s.alive(), 128u);
    }
    // Dropped births consume no birth index.
    QVERIFY(s.births() < 300 * 20);
    // Lowering the limit removes the newest particles; 0 empties the pool.
    const uint32_t oldest = s.particle(0).index;
    set(s, "number_of_particles", 0);
    s.step(Dt);
    QCOMPARE(s.alive(), 0u);
    set(s, "number_of_particles", 2); // 256
    s.step(Dt);
    QCOMPARE(s.alive(), 20u);
    set(s, "number_of_particles", 10);
    QCOMPARE(limitFromIndex(10), 65536u);
    s.step(Dt);
    QCOMPARE(s.capacity(), 65536u);
    Q_UNUSED(oldest);
    // Shrinking keeps the oldest ones.
    Simulator t;
    set(t, "emission_rate", 1000);
    t.simulate(Dt, 10, Affine{}); // 200
    QCOMPARE(t.alive(), 200u);
    const uint32_t first = t.particle(0).index;
    set(t, "number_of_particles", 1); // 128
    set(t, "emission_rate", 0);
    t.step(Dt);
    QCOMPARE(t.alive(), 128u);
    QCOMPARE(t.particle(0).index, first);
    QCOMPARE(t.particle(127).index, first + 127);
}

void TestParticlesCore::burstMode()
{
    // PRT§8.5: burst → limit particles after step 1, none later until reset.
    Simulator s;
    set(s, "number_of_particles", 1);
    set(s, "burst", 1);
    s.step(Dt);
    QCOMPARE(s.alive(), 128u);
    QCOMPARE(s.births(), uint64_t(128));
    for (int k = 0; k < 100; ++k)
        s.step(Dt);
    QCOMPARE(s.births(), uint64_t(128));
    QCOMPARE(s.alive(), 128u);
    for (int k = 0; k < 60; ++k)
        s.step(Dt); // life 3 s = 150 steps
    QCOMPARE(s.alive(), 0u);
    s.simulate(Dt, 100, Affine{});
    QCOMPARE(s.alive(), 0u);
    s.press(Button::ResetSimulation);
    s.step(Dt);
    QCOMPARE(s.alive(), 128u);
    // Switching burst off resumes the continuous flow, switching it on again re-arms it.
    set(s, "burst", 0);
    s.step(Dt);
    QCOMPARE(s.alive(), 128u); // pool full, the stream is dropped
    set(s, "number_of_particles", 2);
    s.simulate(Dt, 10, Affine{});
    QVERIFY(s.alive() > 128 && s.alive() < 256);
    set(s, "burst", 1);
    s.step(Dt);
    QCOMPARE(s.alive(), 256u);
    // The push button through the table.
    QVERIFY(s.set(idx("reset_simulation"), 0));
    QCOMPARE(s.alive(), 0u);
    QCOMPARE(s.births(), uint64_t(0));
}

void TestParticlesCore::lifetimeSpread()
{
    // PRT§8.6 (Modern): life 3, spread 1 → L in [2, 4], mean 3, roughly uniform.
    Simulator s;
    set(s, "number_of_particles", 10);
    set(s, "life_time_spread", 1);
    set(s, "life_time", 3);
    set(s, "burst", 1);
    s.step(Dt);
    QCOMPARE(s.alive(), 65536u);
    double sum = 0;
    int bins[10] = {};
    for (uint32_t i = 0; i < s.alive(); ++i) {
        const float L = s.particle(i).life;
        QVERIFY(L >= 2.0f && L <= 4.0f);
        sum += L;
        ++bins[std::min(9, int((L - 2.0f) / 0.2f))];
    }
    QVERIFY(std::abs(sum / s.alive() - 3.0) < 0.01);
    for (int b : bins)
        QVERIFY(std::abs(b - 6553.6) < 6553.6 * 0.05);
    // L ≤ 0 → not emitted (but counted as born).
    Simulator z;
    set(z, "life_time", 0);
    z.simulate(Dt, 50, Affine{});
    QCOMPARE(z.alive(), 0u);
    QCOMPARE(z.births(), uint64_t(40));
}

void TestParticlesCore::determinism()
{
    auto configure = [](Simulator &s, int seed) {
        set(s, "random_seed", seed);
        set(s, "number_of_particles", 6);
        set(s, "emission_rate", 600);
        set(s, "life_time_spread", 1);
        set(s, "initial_speed_spread", 20);
        set(s, "turbulence_x", 30);
        set(s, "turbulence_y", 10);
        set(s, "turbulence_z", 5);
        set(s, "particle_rotation_speed_spread_z", 45);
        set(s, "size_spread_x", 5);
        set(s, "gravity", 9.81);
        set(s, "air_resistance", 10);
    };
    Simulator a, b, c;
    configure(a, 1234);
    configure(b, 1234);
    configure(c, 1235);
    a.simulate(Dt, 500, Affine{});
    b.simulate(Dt, 500, Affine{});
    c.simulate(Dt, 500, Affine{});
    QVERIFY(a.alive() > 1000);
    QVERIFY(samePool(a, b));
    QVERIFY(!samePool(a, c));
    // Same seed after reset → identical arrays (PRT§8.5).
    std::vector<Simulator::Particle> first;
    Simulator r;
    configure(r, 77);
    r.simulate(Dt, 120, Affine{});
    for (uint32_t i = 0; i < r.alive(); ++i)
        first.push_back(r.particle(i));
    r.simulate(Dt, 37, Affine{});
    r.reset();
    r.simulate(Dt, 120, Affine{});
    QCOMPARE(size_t(r.alive()), first.size());
    for (uint32_t i = 0; i < r.alive(); ++i) {
        const Simulator::Particle p = r.particle(i);
        QVERIFY(std::memcmp(&p, &first[i], sizeof p) == 0);
    }
    // Birth quantities depend on (seed, birth index) only, not on the step timing.
    Simulator x, y;
    configure(x, 9);
    configure(y, 9);
    x.simulate(Dt, 50, Affine{});
    y.simulate(2 * Dt, 25, Affine{});
    const uint32_t n = std::min(x.alive(), y.alive());
    QVERIFY(n > 100);
    for (uint32_t i = 0; i < n; ++i) {
        const Simulator::Particle p = x.particle(i), q = y.particle(i);
        QCOMPARE(p.index, q.index);
        QCOMPARE(p.life, q.life);
        QCOMPARE(p.spin, q.spin);
        QCOMPARE(p.sizeFactor[0], q.sizeFactor[0]);
        QCOMPARE(p.seed, q.seed);
    }
    // The hash itself: fixed values (CPU and a future GPU pass must agree).
    uint32_t v[4] = {0, 0, 0, 0};
    pcg4d(v);
    uint32_t w[4] = {0, 0, 0, 0};
    pcg4d(w);
    QCOMPARE(std::memcmp(v, w, sizeof v), 0);
    float r4[4];
    random4(1, 2, 3, 4, r4);
    for (float u : r4)
        QVERIFY(u >= 0 && u < 1);
}

void TestParticlesCore::emitterSphere_data()
{
    QTest::addColumn<int>("space");
    QTest::addColumn<double>("azimuth");
    QTest::addColumn<double>("polar");
    QTest::newRow("surface default cone") << 0 << 360.0 << 20.0;
    QTest::newRow("all default cone") << 1 << 360.0 << 20.0;
    QTest::newRow("surface sector") << 0 << 90.0 << 120.0;
    QTest::newRow("all full sphere") << 1 << 360.0 << 360.0;
    QTest::newRow("surface ring") << 0 << 360.0 << 180.0;
}

void TestParticlesCore::emitterSphere()
{
    QFETCH(int, space);
    QFETCH(double, azimuth);
    QFETCH(double, polar);
    const double R = 40;
    Simulator s;
    still(s, 7); // 8192
    set(s, "emitter_type", 1);
    set(s, "emitter_space", space);
    set(s, "sphere_radius", R);
    set(s, "opening_angle_x", azimuth);
    set(s, "opening_angle_z", polar);
    set(s, "initial_speed", 1);
    set(s, "reference", 0);
    s.step(Dt);
    QCOMPARE(s.alive(), 8192u);
    const double cosMin = std::cos(std::min(polar, 360.0) / 2 * M_PI / 180);
    double meanY = 0, sumR3 = 0;
    for (uint32_t i = 0; i < s.alive(); ++i) {
        const Simulator::Particle p = s.particle(i);
        const double r = std::sqrt(p.position[0] * p.position[0] + p.position[1] * p.position[1] + p.position[2] * p.position[2]);
        if (space == 0)
            QVERIFY(std::abs(r - R) < 1e-3);
        else
            QVERIFY(r <= R + 1e-3);
        sumR3 += std::pow(r / R, 3);
        // Velocity along the radial direction, speed 1.
        const double vx = p.velocity[0], vy = p.velocity[1], vz = p.velocity[2];
        QVERIFY(std::abs(std::sqrt(vx * vx + vy * vy + vz * vz) - 1) < 1e-5);
        if (r > 1e-3) {
            QVERIFY(std::abs(vx - p.position[0] / r) < 1e-4);
            QVERIFY(std::abs(vy - p.position[1] / r) < 1e-4);
        }
        // Polar cap and azimuth sector.
        QVERIFY(vy >= cosMin - 1e-5);
        if (azimuth < 360 && std::abs(vx) + std::abs(vz) > 1e-4) {
            const double phi = std::atan2(vx, vz) * 180 / M_PI;
            QVERIFY2(std::abs(phi) <= azimuth / 2 + 1e-3, qPrintable(QString::number(phi)));
        }
        meanY += vy;
    }
    meanY /= s.alive();
    // cos θ uniform in [cosMin, 1] → mean (1 + cosMin) / 2.
    QVERIFY(std::abs(meanY - (1 + cosMin) / 2) < 0.02);
    if (space == 1) // uniform volume: E[(r/R)³] = 1/2
        QVERIFY(std::abs(sumR3 / s.alive() - 0.5) < 0.02);
}

void TestParticlesCore::emitterCube_data()
{
    QTest::addColumn<int>("space");
    QTest::newRow("surface") << 0;
    QTest::newRow("all") << 1;
}

void TestParticlesCore::emitterCube()
{
    QFETCH(int, space);
    const double X = 40, Y = 20, Z = 10;
    Simulator s;
    still(s, 8); // 16384
    set(s, "emitter_type", 0);
    set(s, "emitter_space", space);
    set(s, "cube_x", X);
    set(s, "cube_y", Y);
    set(s, "cube_z", Z);
    set(s, "initial_speed", 2);
    s.step(Dt);
    QCOMPARE(s.alive(), 16384u);
    const double h[3] = {X / 2, Y / 2, Z / 2};
    int onAxis[3] = {};
    for (uint32_t i = 0; i < s.alive(); ++i) {
        const Simulator::Particle p = s.particle(i);
        double q[3];
        for (int k = 0; k < 3; ++k) {
            q[k] = p.position[k] / h[k];
            QVERIFY(std::abs(q[k]) <= 1 + 1e-5);
        }
        // Direction: an axis (the face's outward normal), speed 2.
        int axis = -1;
        for (int k = 0; k < 3; ++k)
            if (std::abs(p.velocity[k]) > 1e-6) {
                QCOMPARE(axis, -1);
                axis = k;
                QCOMPARE(std::abs(p.velocity[k]), 2.0f);
            }
        QVERIFY(axis >= 0);
        const double sign = p.velocity[axis] > 0 ? 1 : -1;
        if (space == 0)
            QVERIFY(std::abs(q[axis] - sign) < 1e-5); // on that face
        else // the nearest face in normalised coordinates
            for (int k = 0; k < 3; ++k)
                QVERIFY(std::abs(q[axis]) >= std::abs(q[k]) - 1e-6 && q[axis] * sign >= 0);
        ++onAxis[axis];
    }
    const double n = s.alive();
    if (space == 0) { // face choice ∝ area
        const double total = Y * Z + X * Z + X * Y;
        QVERIFY(std::abs(onAxis[0] / n - Y * Z / total) < 0.02);
        QVERIFY(std::abs(onAxis[1] / n - X * Z / total) < 0.02);
        QVERIFY(std::abs(onAxis[2] / n - X * Y / total) < 0.02);
    } else { // equal thirds of the normalised cube
        for (int k = 0; k < 3; ++k)
            QVERIFY(std::abs(onAxis[k] / n - 1.0 / 3) < 0.02);
    }
}

void TestParticlesCore::emitterFace()
{
    for (int space : {0, 1}) {
        Simulator s;
        still(s, 6);
        set(s, "emitter_type", 2);
        set(s, "emitter_space", space);
        set(s, "cube_x", 30);
        set(s, "cube_y", 500); // ignored
        set(s, "cube_z", 8);
        set(s, "initial_speed", 3);
        s.step(Dt);
        double minX = 1e9, maxX = -1e9;
        for (uint32_t i = 0; i < s.alive(); ++i) {
            const Simulator::Particle p = s.particle(i);
            QCOMPARE(p.position[1], 0.0f);
            QVERIFY(std::abs(p.position[0]) <= 15 && std::abs(p.position[2]) <= 4);
            QCOMPARE(p.velocity[0], 0.0f);
            QCOMPARE(p.velocity[1], 3.0f);
            QCOMPARE(p.velocity[2], 0.0f);
            minX = std::min(minX, double(p.position[0]));
            maxX = std::max(maxX, double(p.position[0]));
        }
        QVERIFY(minX < -14.9 && maxX > 14.9);
    }
}

void TestParticlesCore::kinematics()
{
    // Modern, measured order (PRT§1.2.6 superseded, §11.4): point-like Face emitter, speed 50,
    // gravity g, no drag: born at y 0 with age 0, then semi-implicit Euler: after n further steps
    // y = 50·n·dt − g·dt²·n(n+1)/2.
    const double g = 10;
    Simulator s;
    set(s, "emitter_type", 2);
    set(s, "cube_x", 0.1);
    set(s, "cube_z", 0.1);
    set(s, "emission_rate", 30);
    set(s, "life_time", 100);
    set(s, "gravity", g);
    set(s, "reference", 0);
    s.step(Dt);
    QCOMPARE(s.alive(), 0u);
    s.step(Dt); // E = 1.2: the first birth
    QCOMPARE(s.alive(), 1u);
    const double a0 = 0;
    QCOMPARE(s.particle(0).age, 0.0f);
    QCOMPARE(s.particle(0).position[1], 0.0f);
    for (int n = 1; n <= 100; ++n) {
        s.step(Dt);
        const Simulator::Particle p = s.particle(0);
        const double y = 50 * (a0 + n * Dt) - g * Dt * Dt * n * (n + 1) / 2;
        QVERIFY2(std::abs(p.position[1] - y) < 2e-3, qPrintable(QString("%1 vs %2").arg(p.position[1]).arg(y)));
        QVERIFY(std::abs(p.velocity[1] - (50 - g * n * Dt)) < 1e-3);
        QCOMPARE(p.velocity[0], 0.0f);
        QCOMPARE(p.velocity[2], 0.0f);
    }
}

void TestParticlesCore::measuredModern_data()
{
    // PRT§11.4: the original's icon renders, 5 steps of 0.020 s from reset, Face emitter
    // 0.1 × 0.1 unless noted, one birth per step (rate 50); heights of the drawn particles,
    // oldest (born in step 1, age 4 steps) first.
    QTest::addColumn<QString>("setup");
    QTest::addColumn<QVector<double>>("heights");
    QTest::newRow("clk3 speed 1000, sphere 0.1, polar 0") << "clk3" << QVector<double>{80, 60, 40, 20, 0};
    QTest::newRow("kw2 wind 50000") << "kw2" << QVector<double>{200, 120, 60, 20, 0};
    QTest::newRow("kg2 gravity -50000") << "kg2" << QVector<double>{200, 120, 60, 20, 0};
    QTest::newRow("kd2 speed 1000, drag 10") << "kd2" << QVector<double>{47.232, 39.04, 28.8, 16, 0};
    QTest::newRow("kd speed 1000, drag 50") << "kd" << QVector<double>{0, 0, 0, 0, 0};
}

void TestParticlesCore::measuredModern()
{
    QFETCH(QString, setup);
    QFETCH(QVector<double>, heights);
    Simulator s;
    set(s, "emission_rate", 50);
    set(s, "emitter_type", 2);
    set(s, "cube_x", 0.1);
    set(s, "cube_z", 0.1);
    set(s, "size_scale_x", 2);
    set(s, "size_scale_y", 2);
    set(s, "initial_speed", 0);
    double base = 0;
    if (setup == "clk3") {
        set(s, "initial_speed", 1000);
        set(s, "emitter_type", 1);
        set(s, "sphere_radius", 0.1);
        set(s, "opening_angle_z", 0);
        base = 0.1;
    } else if (setup == "kw2") {
        set(s, "wind_force", 50000);
    } else if (setup == "kg2") {
        set(s, "gravity", -50000);
    } else if (setup == "kd2") {
        set(s, "initial_speed", 1000);
        set(s, "air_resistance", 10);
    } else if (setup == "kd") {
        set(s, "initial_speed", 1000);
        set(s, "air_resistance", 50);
    }
    s.simulate(Dt, 5, Affine{});
    QCOMPARE(s.alive(), 5u);
    for (uint32_t i = 0; i < 5; ++i) {
        const Simulator::Particle p = s.particle(i);
        // clk3: Emitter Space All puts the birth anywhere in the 0.1 sphere.
        QVERIFY2(std::abs(p.position[1] - (heights[int(i)] + base)) < (setup == "clk3" ? 0.11 : 1e-2),
                 qPrintable(QString("%1: %2 vs %3").arg(i).arg(p.position[1]).arg(heights[int(i)] + base)));
        QVERIFY(std::abs(p.age - float((4 - i) * Dt)) < 1e-6f);
    }
    // em1: Face 600 × 0.1, rate 250, speed 1000 → 5 per step, x within ±300, rows 20 apart.
    Simulator e;
    set(e, "emission_rate", 250);
    set(e, "emitter_type", 2);
    set(e, "cube_x", 600);
    set(e, "cube_z", 0.1);
    set(e, "initial_speed", 1000);
    e.simulate(Dt, 5, Affine{});
    QCOMPARE(e.alive(), 25u);
    for (uint32_t i = 0; i < 25; ++i) {
        const Simulator::Particle p = e.particle(i);
        QVERIFY(std::abs(p.position[0]) <= 300);
        QVERIFY(std::abs(p.position[1] - 20.0 * (4 - int(i / 5))) < 1e-2);
    }
    // Same seed → the same picture; another seed → another (PRT§11.2).
    Simulator a, b, c;
    for (Simulator *x : {&a, &b, &c}) {
        set(*x, "emission_rate", 250);
        set(*x, "random_seed", x == &c ? 7 : 0);
        x->simulate(Dt, 5, Affine{});
    }
    QVERIFY(samePool(a, b));
    QVERIFY(!samePool(a, c));
}

void TestParticlesCore::lifeTables()
{
    // The per-particle tables equal the exact curve at multiples of 1/1024 and stay within
    // |Δslope| / 4096 elsewhere.
    for (const char *text : {"0 0 0.1 1 0.8 0.6 1 0", "0 0.33 1 1", "0 0 0.5 0 0.5 1 1 1", "0.3 2 0.7 -1"}) {
        Curve c(text);
        const LifeTable lt = c.table();
        float maxSlope = 0;
        for (size_t k = 0; k + 1 < c.keys(); ++k)
            if (c.keyT(k + 1) > c.keyT(k))
                maxSlope = std::max(maxSlope, std::abs((c.keyValue(k + 1) - c.keyValue(k)) / (c.keyT(k + 1) - c.keyT(k))));
        for (int i = 0; i <= 1024; ++i)
            QCOMPARE(lt.eval(i / 1024.0f), c.eval(i / 1024.0f));
        const bool step = std::string(text).find("0.5 0 0.5 1") != std::string::npos;
        for (int i = 0; i < 10000; ++i) {
            const float t = (i + 0.5f) / 10000.0f;
            const float tol = step ? 1.0f : 2 * maxSlope / 4096 + 1e-5f;
            QVERIFY2(std::abs(lt.eval(t) - c.eval(t)) <= tol, qPrintable(QString("%1 t=%2").arg(text).arg(t)));
        }
        QCOMPARE(lt.eval(-1.0f), c.eval(0.0f));
        QCOMPARE(lt.eval(2.0f), c.eval(1.0f));
        QCOMPARE(lt.eval(std::nanf("")), c.eval(0.0f));
    }
}

void TestParticlesCore::dragWindRotation()
{
    // Drag k [V]: v ← v·max(0, 1 − k·dt) per step.
    {
        Simulator s;
        still(s, 1);
        set(s, "emitter_type", 2);
        set(s, "initial_speed", 50);
        set(s, "air_resistance", 30);
        s.step(Dt); // born with v = 50, age 0
        for (int n = 1; n <= 20; ++n) {
            s.step(Dt);
            QVERIFY(std::abs(s.particle(0).velocity[1] - 50 * std::pow(0.4, n)) < 1e-4);
        }
        set(s, "air_resistance", 50); // 1 − 50·dt = 0: stops at once
        s.step(Dt);
        QCOMPARE(s.particle(0).velocity[1], 0.0f);
    }
    // Wind F along R_x(rot_x)·R_z(rot_z)·ŷ: (0, 0) → +Y [V], (0, 90) → −X, (90, 0) → +Z [I].
    struct Case {
        double rx, rz;
        int axis;
        double sign;
    } cases[] = {{0, 0, 1, 1}, {0, 90, 0, -1}, {90, 0, 2, 1}};
    for (const Case &c : cases) {
        Simulator s;
        still(s, 1);
        set(s, "emitter_type", 2);
        set(s, "wind_force", 20);
        set(s, "wind_rot_x", c.rx);
        set(s, "wind_rot_z", c.rz);
        s.step(Dt);
        s.simulate(Dt, 50, Affine{});
        const Simulator::Particle p = s.particle(0);
        for (int k = 0; k < 3; ++k)
            QVERIFY(std::abs(p.velocity[k] - (k == c.axis ? 20.0 * c.sign : 0.0)) < 1e-3);
    }
    // Start rotation: X 90 turns +Y into +Z, Z 90 turns +Y into −X.
    for (int which : {0, 1}) {
        Simulator s;
        still(s, 1);
        set(s, "emitter_type", 2);
        set(s, "initial_speed", 10);
        set(s, which ? "initial_rot_z" : "initial_rot_x", 90);
        s.step(Dt);
        const Simulator::Particle p = s.particle(0);
        const float expect[2][3] = {{0, 0, 10}, {-10, 0, 0}};
        for (int k = 0; k < 3; ++k)
            QVERIFY(std::abs(p.velocity[k] - expect[which][k]) < 1e-4);
    }
    // Rotation speed: r = ω·age (degrees → the instance's radians).
    {
        Simulator s;
        still(s, 1);
        set(s, "particle_rotation_speed_z", 90);
        s.step(0.125);
        s.simulate(0.125, 4, Affine{}); // age 0.5
        Instance out[128];
        QCOMPARE(s.writeInstances(out, 128), 128u);
        QVERIFY(std::abs(out[0].rotation - float(45 * M_PI / 180)) < 1e-5);
    }
    // Turbulence: velocity spread grows by T per √s around the mean.
    {
        Simulator s;
        still(s, 10);
        set(s, "emitter_type", 2);
        set(s, "turbulence_x", 40);
        s.step(Dt);
        s.simulate(Dt, 100, Affine{}); // 2 s
        double m = 0, m2 = 0;
        for (uint32_t i = 0; i < s.alive(); ++i) {
            const double vx = s.particle(i).velocity[0];
            m += vx;
            m2 += vx * vx;
        }
        m /= s.alive();
        const double sd = std::sqrt(m2 / s.alive() - m * m);
        QVERIFY(std::abs(m) < 1.0);
        QVERIFY2(std::abs(sd - 40 * std::sqrt(2.0)) < 40 * std::sqrt(2.0) * 0.03, qPrintable(QString::number(sd)));
        QCOMPARE(s.particle(5).velocity[1], 0.0f);
    }
}

void TestParticlesCore::curves()
{
    Curve a("0.0 1.0 1.0 0.0");
    QCOMPARE(a.eval(0.25f), 0.75f);
    QCOMPARE(a.eval(-1.0f), 1.0f);
    QCOMPARE(a.eval(2.0f), 0.0f);
    // Unsorted keys are sorted.
    Curve b("1 0 0 1");
    QCOMPARE(b.eval(0.25f), 0.75f);
    // Three keys, interior.
    Curve c("0 0 0.5 1 1 0");
    QCOMPARE(c.eval(0.25f), 0.5f);
    QCOMPARE(c.eval(0.75f), 0.5f);
    QCOMPARE(c.eval(0.5f), 1.0f);
    // A step at equal t: the later key wins from that t on.
    Curve d("0 0 0.5 0 0.5 1 1 1");
    QCOMPARE(d.eval(0.49f), 0.0f);
    QCOMPARE(d.eval(0.5f), 1.0f);
    QCOMPARE(d.eval(0.75f), 1.0f);
    // Default size curve: a third at birth, full at death.
    Curve sz(DefaultSizeCurve);
    QCOMPARE(sz.eval(0.0f), 0.33f);
    QVERIFY(std::abs(sz.eval(0.5f) - 0.665f) < 1e-6);
    // Many keys (binary search path) against the linear law.
    std::string many;
    for (int i = 0; i <= 100; ++i) {
        const double t = i / 100.0;
        many += QString("%1 %2 ").arg(t, 0, 'g', 17).arg(t * t, 0, 'g', 17).toStdString();
    }
    Curve m(many);
    QCOMPARE(m.keys(), size_t(101));
    for (int i = 0; i < 1000; ++i) {
        const double t = (i + 0.37) / 1000.0;
        const int k = std::min(99, int(t * 100));
        const double t0 = k / 100.0, t1 = (k + 1) / 100.0;
        const double ref = t0 * t0 + (t - t0) * (t1 * t1 - t0 * t0) / (t1 - t0);
        QVERIFY(std::abs(m.eval(float(t)) - ref) < 1e-5);
    }
    // Locale independence: the decimal point is always '.'.
    Curve dot("0 0.5 1 0.5");
    QCOMPARE(dot.eval(0.3f), 0.5f);
}

void TestParticlesCore::curvesMalformed()
{
    const char *def = "0.0 1.0 1.0 0.0";
    // Unusable → the default; set() reports it.
    for (const char *bad : {"", "   ", "abc", "0.5", "x y z", "nan inf", "1e999 1", "--", "\t\n"}) {
        Curve c;
        QVERIFY2(!c.set(bad, def), bad);
        QCOMPARE(c.eval(0.25f), 0.75f);
    }
    // Neither usable → the constant.
    Curve none;
    QVERIFY(!none.set("garbage", "", 0.5f));
    QCOMPARE(none.eval(0.3f), 0.5f);
    // A trailing incomplete key is ignored; one key → constant.
    Curve one;
    QVERIFY(one.set("0 1 0.5", def));
    QCOMPARE(one.keys(), size_t(1));
    QCOMPARE(one.eval(0.9f), 1.0f);
    // Junk between numbers, '+' signs, commas as separators, NaN / inf skipped.
    Curve junk;
    QVERIFY(junk.set("t=0;v=+1, then t=1 v=+0 #", def));
    QCOMPARE(junk.keys(), size_t(2));
    QCOMPARE(junk.eval(0.25f), 0.75f);
    Curve comma;
    QVERIFY(comma.set("0,5 1", def)); // numbers 0 5 1 → key (0, 5)
    QCOMPARE(comma.eval(0.7f), 5.0f);
    Curve special;
    QVERIFY(special.set("nan 1 inf 2 0 0.5 1 1", def)); // 1 2 0 0.5 1 1 → (0 .5) (1 2) (1 1)
    QCOMPARE(special.keys(), size_t(3));
    QCOMPARE(special.eval(0.5f), 1.25f);
    QCOMPARE(special.eval(1.0f), 1.0f);
    // [V] the renderer stores a quoted SET verbatim, quotes included (PRT§5.3): still a curve.
    Curve quoted;
    QVERIFY(quoted.set("\"0.0 1.0 0.5 0.25 1.0 0.0\"", def));
    QCOMPARE(quoted.keys(), size_t(3));
    QCOMPARE(quoted.eval(0.75f), 0.125f);
    // Huge and tiny numbers stay finite.
    Curve huge;
    QVERIFY(huge.set("0 1e300 1 -1e300", def));
    QVERIFY(std::isfinite(huge.eval(0.5f)));
    // Embedded NUL bytes, UTF-8, control characters.
    const char raw[] = "0\0 1 \xC5\x82 1\x01 0";
    Curve bytes;
    QVERIFY(bytes.set(std::string_view(raw, sizeof raw - 1), def));
    QCOMPARE(bytes.eval(0.25f), 0.75f);
    // A 65536-character string (the return-value maximum) is bounded to MaxCurveKeys keys.
    std::string longText;
    while (longText.size() < 65536)
        longText += "0.5 0.25 ";
    Curve big;
    QVERIFY(big.set(longText, def));
    QCOMPARE(big.keys(), MaxCurveKeys);
    QCOMPARE(big.eval(0.9f), 0.25f);
    // The simulator falls back too: a broken alpha curve keeps the default law, the text is kept.
    Simulator s;
    setText(s, "alpha_curve", "not a curve");
    QCOMPARE(s.params().alphaCurveText, std::string("not a curve"));
    QCOMPARE(s.params().alphaCurve.eval(0.25f), 0.75f);
    setText(s, "alpha_return_value", "whatever { } \"");
    QCOMPARE(s.params().alphaReturnValue, std::string("whatever { } \""));
}

void TestParticlesCore::gradient()
{
    Gradient g("0 1 0 0 1 0 0 1");
    Rgb c = g.eval(0.5f);
    QCOMPARE(c.r, 0.5f);
    QCOMPARE(c.g, 0.0f);
    QCOMPARE(c.b, 0.5f);
    c = g.eval(-1);
    QCOMPARE(c.r, 1.0f);
    c = g.eval(5);
    QCOMPARE(c.b, 1.0f);
    // Incomplete → the fallback, nothing usable → white.
    Gradient bad;
    QVERIFY(!bad.set("0 1 0", DefaultColor));
    QCOMPARE(bad.keys(), size_t(2));
    QCOMPARE(bad.eval(0.3f).g, 1.0f);
    Gradient none;
    QVERIFY(!none.set("x", "y"));
    QCOMPARE(none.eval(0.3f).r, 1.0f);
    // sRGB-encoded keys decode to linear before the interpolation.
    Gradient s("0 0.5 0.5 0.5 1 0.5 0.5 0.5", {}, true);
    QVERIFY(std::abs(s.eval(0.3f).r - 0.21404f) < 1e-4);
    QCOMPARE(srgbToLinear(1.0f), 1.0f);
    QCOMPARE(srgbToLinear(0.0f), 0.0f);
    // Many keys.
    std::string many;
    for (int i = 0; i < 40; ++i)
        many += QString("%1 %2 0 0 ").arg(i / 39.0, 0, 'g', 17).arg(i % 2).toStdString();
    Gradient m(many);
    QCOMPARE(m.keys(), size_t(40));
    QVERIFY(std::abs(m.eval(0.5f / 39).r - 0.5f) < 1e-4);
    QVERIFY(std::abs(m.eval(1.5f / 39).r - 0.5f) < 1e-4);
    QCOMPARE(m.eval(2.0f / 39).r, 0.0f);
    // The simulator decodes the colour keys (Model::gradientSrgbKeys) in the instances.
    Simulator sim;
    still(sim, 1);
    setText(sim, "color", "0 0.5 0.5 0.5 1 0.5 0.5 0.5");
    sim.step(Dt);
    Instance out[128];
    QCOMPARE(sim.writeInstances(out, 128), 128u);
    QVERIFY(std::abs(out[0].color[0] - 0.21404f) < 1e-4);
    sim.model().gradientSrgbKeys = false;
    sim.writeInstances(out, 128);
    QCOMPARE(out[0].color[0], 0.5f);
}

void TestParticlesCore::tilesOverLife()
{
    // H 4, V 2, linear: tile = floor(t·8); life 1 s and dt 1/8 give exact t.
    Simulator s;
    still(s, 1);
    set(s, "life_time", 1);
    set(s, "texture_horizontal_tiles", 4);
    set(s, "texture_vertical_tiles", 2);
    s.step(0.125); // born, age 0
    Instance out[128];
    const uint32_t linear[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    for (int k = 0; k < 8; ++k) {
        if (k)
            s.step(0.125);
        QCOMPARE(s.writeInstances(out, 128), 128u);
        QCOMPARE(out[0].t, float(k * 0.125));
        QCOMPARE(out[0].tile, linear[k]);
        // Alpha "1 → 0", size a third → full, default white.
        QCOMPARE(out[0].color[3], 1.0f - float(k * 0.125));
        QVERIFY(std::abs(out[0].size[0] - 30 * (0.33f + 0.67f * float(k * 0.125))) < 1e-4);
        QCOMPARE(out[0].color[0], 1.0f);
        QCOMPARE(out[0].index, 0u);
    }
    s.step(0.125); // t = 1 → dead
    QCOMPARE(s.alive(), 0u);
    // Tile curve "0 0 1 0.5": half of the sheet over the life; values past the sheet clamp.
    struct Case {
        const char *curve;
        uint32_t expect[8];
    } cases[] = {{"0 0 1 0.5", {0, 0, 1, 1, 2, 2, 3, 3}}, {"0 2 1 2", {7, 7, 7, 7, 7, 7, 7, 7}},
                 {"0 -1 1 -1", {0, 0, 0, 0, 0, 0, 0, 0}}, {"0 0 0.5 1 1 0", {0, 2, 4, 6, 7, 6, 4, 2}}};
    for (const Case &c : cases) {
        s.reset();
        set(s, "tile_linear", 0);
        setText(s, "tile_curve", c.curve);
        s.step(0.125);
        for (int k = 0; k < 8; ++k) {
            if (k)
                s.step(0.125);
            s.writeInstances(out, 128);
            QVERIFY2(out[0].tile == c.expect[k], qPrintable(QString("%1 k=%2 tile=%3").arg(c.curve).arg(k).arg(out[0].tile)));
        }
    }
    // The uv rectangle of a tile (row-major from the top-left, uv origin bottom-left).
    float r[4];
    tileRect(5, 4, 2, r);
    QCOMPARE(r[0], 0.25f);
    QCOMPARE(r[2], 0.5f);
    QCOMPARE(r[1], 0.0f);
    QCOMPARE(r[3], 0.5f);
    tileRect(0, 4, 2, r);
    QCOMPARE(r[1], 0.5f);
    QCOMPARE(r[3], 1.0f);
}

void TestParticlesCore::depthSort()
{
    Simulator s;
    set(s, "number_of_particles", 8);
    set(s, "emitter_type", 1);
    set(s, "emitter_space", 1);
    set(s, "opening_angle_z", 360);
    set(s, "sphere_radius", 200);
    set(s, "burst", 1);
    s.step(Dt);
    const uint32_t n = s.alive();
    QCOMPARE(n, 16384u);
    std::vector<Instance> out(n);
    // Camera on +Z looking down −Z: distance = −z + 500 (farther = more negative z).
    const float plane[4] = {0, 0, -1, 500};
    QCOMPARE(s.writeInstances(out.data(), n, plane), n);
    // Back to front within the 16-bit key resolution (range / 65535).
    auto ordered = [&](const float *pl) {
        auto dist = [&](const Instance &o) { return pl[0] * o.position[0] + pl[1] * o.position[1] + pl[2] * o.position[2]; };
        float lo = 1e30f, hi = -1e30f;
        for (const Instance &o : out) {
            lo = std::min(lo, dist(o));
            hi = std::max(hi, dist(o));
        }
        const float tol = (hi - lo) / 65535.0f * 1.01f + 1e-4f;
        for (uint32_t i = 1; i < n; ++i)
            if (dist(out[i - 1]) < dist(out[i]) - tol)
                return false;
        return true;
    };
    QVERIFY(ordered(plane));
    // Every particle once.
    std::vector<char> seen(n, 0);
    for (const Instance &o : out) {
        QVERIFY(o.index < n && !seen[o.index]);
        seen[o.index] = 1;
    }
    // A tilted view direction.
    const float tilted[4] = {0.3f, -0.4f, -0.866f, 0};
    s.writeInstances(out.data(), n, tilted);
    QVERIFY(ordered(tilted));
    // The pool now follows the drawn order.
    for (uint32_t i = 0; i < n; ++i)
        QCOMPARE(s.particle(i).index, out[i].index);
    // Sorting off (or no plane): the pool order.
    set(s, "sort_particles", 0);
    std::vector<Instance> again(n);
    s.writeInstances(again.data(), n, plane);
    for (uint32_t i = 0; i < n; ++i)
        QCOMPARE(again[i].index, out[i].index);
    Simulator fresh;
    set(fresh, "number_of_particles", 8);
    set(fresh, "burst", 1);
    fresh.step(Dt);
    fresh.writeInstances(out.data(), n, nullptr); // never sorted: oldest first
    for (uint32_t i = 0; i < n; ++i)
        QCOMPARE(out[i].index, i);
    // maxCount bounds the output; the whole pool is still kept (and reordered).
    set(s, "sort_particles", 1);
    QCOMPARE(s.writeInstances(out.data(), 10, plane), 10u);
    QCOMPARE(s.alive(), n);
    std::vector<char> kept(n, 0);
    for (uint32_t i = 0; i < n; ++i)
        kept[s.particle(i).index] = 1;
    QVERIFY(std::all_of(kept.begin(), kept.end(), [](char c) { return c == 1; }));
    s.writeInstances(out.data(), n, plane);
    // Bounds include the sprite extents.
    const Bounds &b = s.bounds();
    QVERIFY(!b.empty);
    QVERIFY(b.min[0] < -190 && b.max[0] > 190);
    QVERIFY(b.max[0] <= 200 + 30 + 1e-3f); // centre + (sx + sy) / 2 at most
}

void TestParticlesCore::references()
{
    Affine m;
    m.m[12] = 100; // emitter at x = 100
    // World: born through the emitter matrix, then independent of it (trails).
    Simulator w;
    still(w, 1);
    set(w, "emitter_type", 2);
    set(w, "cube_x", 0.1);
    set(w, "cube_z", 0.1);
    set(w, "initial_speed", 10);
    QCOMPARE(int(w.batch().reference), int(Reference::World));
    w.step(Dt, m);
    QVERIFY(std::abs(w.particle(0).position[0] - 100) < 0.1);
    Affine moved = m;
    moved.m[12] = 300;
    w.step(Dt, moved);
    QVERIFY(std::abs(w.particle(0).position[0] - 100) < 0.1);
    QVERIFY(std::abs(w.particle(0).position[1] - 10 * Dt) < 1e-4);
    // A rotated emitter turns the emission direction (World).
    Simulator r;
    still(r, 1);
    set(r, "emitter_type", 2);
    set(r, "initial_speed", 10);
    Affine rotZ; // 90° about Z: +Y → −X
    rotZ.m[0] = 0, rotZ.m[1] = 1, rotZ.m[4] = -1, rotZ.m[5] = 0;
    r.step(Dt, rotZ);
    QVERIFY(std::abs(r.particle(0).velocity[0] + 10) < 1e-4);
    // Local: emitter space, the matrix is ignored.
    Simulator l;
    still(l, 1);
    set(l, "emitter_type", 2);
    set(l, "cube_x", 0.1);
    set(l, "cube_z", 0.1);
    set(l, "reference", 0);
    l.step(Dt, m);
    QVERIFY(std::abs(l.particle(0).position[0]) < 0.1);
    QCOMPARE(int(l.batch().reference), int(Reference::Local));
    // Switching Local → World converts the live particles with the current matrix, and back.
    set(l, "reference", 1);
    l.step(Dt, m);
    QVERIFY(std::abs(l.particle(0).position[0] - 100) < 0.1);
    set(l, "reference", 0);
    l.step(Dt, m);
    QVERIFY(std::abs(l.particle(0).position[0]) < 0.1);
    // Continuous births in World use the emitter matrix at the end of the step [V: no in-step
    // ages]; with Model::subStepBirths they interpolate it over the step (no clumping).
    {
        Simulator c;
        set(c, "emission_rate", 500);
        set(c, "emitter_type", 2);
        set(c, "cube_x", 0.1);
        set(c, "cube_z", 0.1);
        set(c, "initial_speed", 0);
        c.step(Dt, Affine{});
        c.step(Dt, m);
        QCOMPARE(c.alive(), 20u);
        for (uint32_t i = 10; i < 20; ++i)
            QVERIFY(std::abs(c.particle(i).position[0] - 100) < 0.1);
    }
    Simulator c;
    c.model().subStepBirths = true;
    set(c, "emission_rate", 500);
    set(c, "emitter_type", 2);
    set(c, "cube_x", 0.1);
    set(c, "cube_z", 0.1);
    set(c, "initial_speed", 0);
    c.step(Dt, Affine{});
    c.step(Dt, m); // emitter jumps 0 → 100 over this step
    QCOMPARE(c.alive(), 20u);
    for (uint32_t i = 10; i < 20; ++i) {
        const float x = c.particle(i).position[0];
        QVERIFY(x > 0 && x <= 100.1f);
        if (i > 10)
            QVERIFY(x > c.particle(i - 1).position[0]);
    }
}

void TestParticlesCore::pauseReset()
{
    Simulator s;
    set(s, "emission_rate", 100);
    s.simulate(Dt, 30, Affine{});
    const uint32_t n = s.alive();
    Simulator copy = s;
    set(s, "pause_simulation", 1);
    s.simulate(Dt, 20, Affine{});
    QVERIFY(samePool(s, copy));
    QCOMPARE(s.stepCount(), copy.stepCount());
    set(s, "pause_simulation", 0);
    s.step(Dt);
    QVERIFY(s.alive() != n || s.stepCount() == copy.stepCount() + 1);
    s.reset();
    QCOMPARE(s.alive(), 0u);
    QCOMPARE(s.births(), uint64_t(0));
    QCOMPARE(s.stepCount(), uint64_t(0));
    // dt ≤ 0 or NaN is no step.
    s.step(0);
    s.step(-1);
    s.step(std::nan(""));
    QCOMPARE(s.stepCount(), uint64_t(0));
    // Build buttons are accepted and change nothing.
    s.simulate(Dt, 10, Affine{});
    copy = s;
    for (const char *b : {"build_tile", "build_alpha", "build_size_x", "build_size_y"})
        QVERIFY(s.set(idx(b), 0));
    QVERIFY(samePool(s, copy));
}

namespace {

void configurePerf(Simulator &s)
{
    set(s, "number_of_particles", 10);
    set(s, "emission_rate", 30000);
    set(s, "life_time", 3);
    set(s, "life_time_spread", 0.5);
    set(s, "initial_speed_spread", 10);
    set(s, "gravity", 9.81);
    set(s, "wind_force", 3);
    set(s, "wind_rot_z", 20);
    set(s, "air_resistance", 5);
    set(s, "turbulence_x", 5);
    set(s, "turbulence_y", 5);
    set(s, "turbulence_z", 5);
    set(s, "particle_rotation_speed_z", 30);
    set(s, "particle_rotation_speed_spread_z", 30);
    set(s, "size_spread_x", 4);
    set(s, "size_spread_y", 4);
    set(s, "texture_horizontal_tiles", 4);
    set(s, "texture_vertical_tiles", 4);
    setText(s, "color", "0 1 0.8 0.2 0.5 1 0.3 0.1 1 0.2 0.2 0.2");
    setText(s, "alpha_curve", "0 0 0.1 1 0.8 0.6 1 0");
}

} // namespace

void TestParticlesCore::parallelMatchesSerial()
{
    Pool pool(4);
    Simulator a, b;
    configurePerf(a);
    configurePerf(b);
    b.setParallel([&](unsigned tasks, TaskRef fn) { pool.run(tasks, fn); }, 4096);
    std::vector<Instance> oa(MaxParticles), ob(MaxParticles);
    const float plane[4] = {0.1f, 0.2f, -0.97f, 1000};
    for (int k = 0; k < 200; ++k) {
        a.step(Dt);
        b.step(Dt);
        if (k % 50 == 49) {
            QVERIFY(samePool(a, b));
            const uint32_t na = a.writeInstances(oa.data(), MaxParticles, plane);
            const uint32_t nb = b.writeInstances(ob.data(), MaxParticles, plane);
            QCOMPARE(na, nb);
            QVERIFY(std::memcmp(oa.data(), ob.data(), na * sizeof(Instance)) == 0);
            for (int k = 0; k < 3; ++k) {
                QCOMPARE(a.bounds().min[k], b.bounds().min[k]);
                QCOMPARE(a.bounds().max[k], b.bounds().max[k]);
            }
        }
    }
    QVERIFY(a.alive() > 65000);
}

void TestParticlesCore::perf()
{
    // PRT§8.14 / the Phase A budget: 65 536 particles (rate 30 000, life 3, turbulence, 4 × 4
    // tiles), one step + the instances sorted back to front ≤ 2.5 ms on the development machine
    // (optimised builds), single-threaded and with a chunked worker pool.
    std::vector<Instance> out(MaxParticles);
    const float plane[4] = {0.1f, 0.2f, -0.97f, 1000};
    auto measure = [&](Simulator &s, const char *label, double &median) {
        configurePerf(s);
        s.simulate(Dt, 300, Affine{}); // warm up: the pool is full
        QCOMPARE(s.alive(), 65536u);
        std::vector<double> stepMs, writeMs, totalMs;
        for (int k = 0; k < 300; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            s.step(Dt);
            const auto t1 = std::chrono::steady_clock::now();
            const uint32_t n = s.writeInstances(out.data(), MaxParticles, plane);
            const auto t2 = std::chrono::steady_clock::now();
            QVERIFY(n >= 65000);
            stepMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            writeMs.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
            totalMs.push_back(std::chrono::duration<double, std::milli>(t2 - t0).count());
        }
        auto pct = [](std::vector<double> v, double p) {
            std::sort(v.begin(), v.end());
            return v[std::min(v.size() - 1, size_t(p * v.size()))];
        };
        qInfo("%s: step median %.3f ms, sort+instances median %.3f ms, total median %.3f ms, p99 %.3f ms", label,
              pct(stepMs, 0.5), pct(writeMs, 0.5), pct(totalMs, 0.5), pct(totalMs, 0.99));
        median = pct(totalMs, 0.5);
    };
    Simulator serial;
    double single = 1e9, multi = 1e9;
    measure(serial, "single-threaded", single);
    Pool pool(std::max(2u, std::min(8u, std::thread::hardware_concurrency())));
    Simulator parallel;
    parallel.setParallel([&](unsigned tasks, TaskRef fn) { pool.run(tasks, fn); }, 8192);
    measure(parallel, "chunked parallel", multi);
    // The 2.5 ms gate needs a quiet machine (other builds share the caches and the clock):
    // OBC_PRT_BENCH=1 applies it; otherwise only a gross regression fails.
    const double best = std::min(single, multi);
#if defined(NDEBUG) || defined(__OPTIMIZE__)
    const double gate = qEnvironmentVariableIsEmpty("OBC_PRT_BENCH") ? 30.0 : 2.5;
#else
    const double gate = 300.0;
#endif
    QVERIFY2(best <= gate, qPrintable(QString("median %1 ms > %2 ms").arg(best).arg(gate)));
}

QTEST_GUILESS_MAIN(TestParticlesCore)
#include "tst_particles_core.moc"
