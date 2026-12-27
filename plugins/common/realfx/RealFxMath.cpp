// Maths, random numbers, curves and noise of the RealFX core (PRT§1.2).
#include "RealFxKit.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <numeric>

namespace obc::rfx {

// --- Affine ------------------------------------------------------------------------------------

Affine Affine::fromMat4(const Mat4 &m)
{
    Affine r;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            r.a[size_t(row * 3 + col)] = m.at(row, col);
    r.t = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    return r;
}

Mat4 Affine::toMat4() const
{
    Mat4 m = Mat4::identity();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            m.at(row, col) = a[size_t(row * 3 + col)];
    m.at(0, 3) = t.x;
    m.at(1, 3) = t.y;
    m.at(2, 3) = t.z;
    return m;
}

Affine Affine::operator*(const Affine &o) const
{
    Affine r;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            r.a[size_t(row * 3 + col)] = a[size_t(row * 3)] * o.a[size_t(col)] + a[size_t(row * 3 + 1)] * o.a[size_t(3 + col)]
                                         + a[size_t(row * 3 + 2)] * o.a[size_t(6 + col)];
    r.t = point(o.t);
    return r;
}

Affine Affine::inverse() const
{
    const double c00 = a[4] * a[8] - a[5] * a[7], c01 = a[5] * a[6] - a[3] * a[8], c02 = a[3] * a[7] - a[4] * a[6];
    const double det = a[0] * c00 + a[1] * c01 + a[2] * c02;
    Affine r;
    if (std::abs(det) < 1e-300) {
        r.t = -t;
        return r;
    }
    const double id = 1.0 / det;
    r.a = {c00 * id, (a[2] * a[7] - a[1] * a[8]) * id, (a[1] * a[5] - a[2] * a[4]) * id,
           c01 * id, (a[0] * a[8] - a[2] * a[6]) * id, (a[2] * a[3] - a[0] * a[5]) * id,
           c02 * id, (a[1] * a[6] - a[0] * a[7]) * id, (a[0] * a[4] - a[1] * a[3]) * id};
    r.t = -r.vector(t);
    return r;
}

Affine rotX(double deg)
{
    const double c = std::cos(obc::math::radians(deg)), s = std::sin(obc::math::radians(deg));
    Affine r;
    r.a = {1, 0, 0, 0, c, -s, 0, s, c};
    return r;
}
Affine rotY(double deg)
{
    const double c = std::cos(obc::math::radians(deg)), s = std::sin(obc::math::radians(deg));
    Affine r;
    r.a = {c, 0, s, 0, 1, 0, -s, 0, c};
    return r;
}
Affine rotZ(double deg)
{
    const double c = std::cos(obc::math::radians(deg)), s = std::sin(obc::math::radians(deg));
    Affine r;
    r.a = {c, -s, 0, s, c, 0, 0, 0, 1};
    return r;
}

// --- Random numbers ----------------------------------------------------------------------------

uint64_t splitmix64(uint64_t &state)
{
    uint64_t z = (state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

void Rng::reseed(uint64_t seed)
{
    uint64_t s = seed;
    for (uint64_t &w : m_s)
        w = splitmix64(s);
}

namespace {
inline uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
inline uint64_t fmix(uint64_t h)
{
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return h;
}
} // namespace

uint64_t Rng::next()
{
    const uint64_t result = rotl(m_s[1] * 5, 7) * 9;
    const uint64_t t = m_s[1] << 17;
    m_s[2] ^= m_s[0];
    m_s[3] ^= m_s[1];
    m_s[1] ^= m_s[2];
    m_s[0] ^= m_s[3];
    m_s[2] ^= t;
    m_s[3] = rotl(m_s[3], 45);
    return result;
}

uint64_t hash64(uint64_t seed, uint64_t a, uint64_t b, uint64_t c)
{
    uint64_t h = seed ^ 0x2545F4914F6CDD1Dull;
    h = fmix(h ^ (a * 0x9E3779B97F4A7C15ull));
    h = fmix(h ^ (b * 0xC2B2AE3D27D4EB4Full));
    return fmix(h ^ (c * 0x165667B19E3779F9ull));
}

double hashU(uint64_t seed, uint64_t a, uint64_t b, uint64_t c) { return double(hash64(seed, a, b, c) >> 11) * 0x1.0p-53; }

// --- Worker pool -------------------------------------------------------------------------------

struct WorkerPool::Shared {
    std::mutex mutex;
    std::condition_variable wake, done;
    uint64_t generation = 0;
    int pending = 0;
    bool quit = false;
    size_t n = 0;
    const std::function<void(size_t, size_t)> *work = nullptr;
    int parts = 1;
};

WorkerPool::WorkerPool(int threads) : m_shared(std::make_unique<Shared>())
{
    for (int i = 1; i < threads; ++i)
        m_workers.emplace_back([this, i] { loop(i); });
    m_shared->parts = int(m_workers.size()) + 1;
}

WorkerPool::~WorkerPool()
{
    {
        std::lock_guard<std::mutex> lock(m_shared->mutex);
        m_shared->quit = true;
    }
    m_shared->wake.notify_all();
    for (std::thread &t : m_workers)
        t.join();
}

void WorkerPool::loop(int index)
{
    Shared &sh = *m_shared;
    uint64_t seen = 0;
    for (;;) {
        size_t n;
        const std::function<void(size_t, size_t)> *work;
        {
            std::unique_lock<std::mutex> lock(sh.mutex);
            sh.wake.wait(lock, [&] { return sh.quit || sh.generation != seen; });
            if (sh.quit)
                return;
            seen = sh.generation;
            n = sh.n;
            work = sh.work;
        }
        const size_t chunk = (n + size_t(sh.parts) - 1) / size_t(sh.parts);
        const size_t b = std::min(n, size_t(index) * chunk), e = std::min(n, b + chunk);
        if (b < e)
            (*work)(b, e);
        {
            std::lock_guard<std::mutex> lock(sh.mutex);
            if (--sh.pending == 0)
                sh.done.notify_one();
        }
    }
}

void WorkerPool::run(size_t n, const std::function<void(size_t, size_t)> &work)
{
    if (m_workers.empty() || n < 2) {
        work(0, n);
        return;
    }
    Shared &sh = *m_shared;
    {
        std::lock_guard<std::mutex> lock(sh.mutex);
        sh.n = n;
        sh.work = &work;
        sh.pending = int(m_workers.size());
        ++sh.generation;
    }
    sh.wake.notify_all();
    const size_t chunk = (n + size_t(sh.parts) - 1) / size_t(sh.parts);
    work(0, std::min(n, chunk));
    std::unique_lock<std::mutex> lock(sh.mutex);
    sh.done.wait(lock, [&] { return sh.pending == 0; });
}

// --- Curves ------------------------------------------------------------------------------------

bool KeyCurve::parse(std::string_view text, std::string_view fallback, int group)
{
    m_group = group < 2 ? 2 : group;
    const size_t g = size_t(m_group);
    auto load = [&](std::string_view s) {
        std::vector<double> v = obc::cfx::numbers(s);
        v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
        const size_t keys = v.size() / g;
        v.resize(keys * g);
        std::vector<size_t> order(keys);
        std::iota(order.begin(), order.end(), size_t(0));
        std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t j) { return v[i * g] < v[j * g]; });
        m_values.clear();
        m_values.reserve(v.size());
        for (size_t k : order)
            m_values.insert(m_values.end(), v.begin() + std::ptrdiff_t(k * g), v.begin() + std::ptrdiff_t(k * g + g));
        return keys > 0;
    };
    if (load(text))
        return true;
    load(fallback);
    return false;
}

void KeyCurve::eval(double t, double *out) const
{
    const size_t g = size_t(m_group), n = g - 1, keys = keyCount();
    if (keys == 0) {
        std::fill(out, out + n, 0.0);
        return;
    }
    const double *v = m_values.data();
    if (!(t > v[0])) { // also NaN
        std::copy(v + 1, v + g, out);
        return;
    }
    const double *last = v + (keys - 1) * g;
    if (t >= last[0]) {
        std::copy(last + 1, last + g, out);
        return;
    }
    size_t lo = 0, hi = keys - 1; // t_lo < t < t_hi … invariant t_lo ≤ t < t_hi
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        if (v[mid * g] <= t)
            lo = mid;
        else
            hi = mid;
    }
    const double *a = v + lo * g, *b = v + hi * g;
    const double f = (t - a[0]) / (b[0] - a[0]);
    for (size_t i = 0; i < n; ++i)
        out[i] = a[1 + i] + (b[1 + i] - a[1 + i]) * f;
}

// --- Noise ------------------------------------------------------------------------------------

namespace {

// The 32 gradients of 4-D improved noise: the permutations of (0, ±1, ±1, ±1).
constexpr int8_t kGrad4[32][4] = {
    {0, 1, 1, 1},   {0, 1, 1, -1},   {0, 1, -1, 1},   {0, 1, -1, -1},  {0, -1, 1, 1},  {0, -1, 1, -1},  {0, -1, -1, 1},  {0, -1, -1, -1},
    {1, 0, 1, 1},   {1, 0, 1, -1},   {1, 0, -1, 1},   {1, 0, -1, -1},  {-1, 0, 1, 1},  {-1, 0, 1, -1},  {-1, 0, -1, 1},  {-1, 0, -1, -1},
    {1, 1, 0, 1},   {1, 1, 0, -1},   {1, -1, 0, 1},   {1, -1, 0, -1},  {-1, 1, 0, 1},  {-1, 1, 0, -1},  {-1, -1, 0, 1},  {-1, -1, 0, -1},
    {1, 1, 1, 0},   {1, 1, -1, 0},   {1, -1, 1, 0},   {1, -1, -1, 0},  {-1, 1, 1, 0},  {-1, 1, -1, 0},  {-1, -1, 1, 0},  {-1, -1, -1, 0}};


} // namespace

void Noise4::reseed(uint64_t seed)
{
    uint64_t s = seed ^ 0x6A09E667F3BCC909ull;
    std::array<uint8_t, 256> p;
    std::iota(p.begin(), p.end(), uint8_t(0));
    for (int i = 255; i > 0; --i) {
        const int j = int(splitmix64(s) % uint64_t(i + 1));
        std::swap(p[size_t(i)], p[size_t(j)]);
    }
    for (size_t i = 0; i < 512; ++i)
        m_perm[i] = p[i & 255];
    for (Grad &g : m_grad) {
        const uint64_t r = splitmix64(s);
        for (int ch = 0; ch < 4; ++ch)
            for (int c = 0; c < 4; ++c)
                g.g[c][ch] = ch < 3 ? float(kGrad4[(r >> (8 * ch)) & 31][c]) : 0.0f;
    }
}

namespace {

struct alignas(16) V4 {
    float c[4];
};
inline float fadef(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
inline V4 cornerDot(const float (&g)[4][4], float dx, float dy, float dz, float dw)
{
    V4 r;
    for (int c = 0; c < 4; ++c)
        r.c[c] = g[0][c] * dx + g[1][c] * dy + g[2][c] * dz + g[3][c] * dw;
    return r;
}
inline V4 mix(const V4 &a, const V4 &b, float t)
{
    V4 r;
    for (int c = 0; c < 4; ++c)
        r.c[c] = a.c[c] + (b.c[c] - a.c[c]) * t;
    return r;
}

} // namespace

Vec3 Noise4::eval(double x, double y, double z, double w) const
{
    // floor without the libm call (exact for |x| < 2^62; the field wraps every 256 cells anyway).
    auto ifloor = [](double v) {
        const int64_t i = int64_t(v);
        return double(v < double(i) ? i - 1 : i);
    };
    const double flx = ifloor(x), fly = ifloor(y), flz = ifloor(z), flw = ifloor(w);
    const int X = int(int64_t(flx) & 255), Y = int(int64_t(fly) & 255), Z = int(int64_t(flz) & 255), W = int(int64_t(flw) & 255);
    const float fx = float(x - flx), fy = float(y - fly), fz = float(z - flz), fw = float(w - flw);
    const float u = fadef(fx), v = fadef(fy), s = fadef(fz), t = fadef(fw);
    const uint8_t *P = m_perm.data();
    V4 lw[2];
    for (int l = 0; l < 2; ++l) {
        const float dw = fw - float(l);
        V4 lz[2];
        for (int k = 0; k < 2; ++k) {
            const float dz = fz - float(k);
            V4 ly[2];
            for (int j = 0; j < 2; ++j) {
                const float dy = fy - float(j);
                const int a0 = P[P[P[X] + Y + j] + Z + k], a1 = P[P[P[X + 1] + Y + j] + Z + k];
                const V4 c0 = cornerDot(m_grad[P[a0 + W + l]].g, fx, dy, dz, dw);
                const V4 c1 = cornerDot(m_grad[P[a1 + W + l]].g, fx - 1.0f, dy, dz, dw);
                ly[j] = mix(c0, c1, u);
            }
            lz[k] = mix(ly[0], ly[1], v);
        }
        lw[l] = mix(lz[0], lz[1], s);
    }
    const V4 r = mix(lw[0], lw[1], t);
    auto clamp1 = [](float q) { return double(q < -1 ? -1 : (q > 1 ? 1 : q)); };
    return {clamp1(r.c[0]), clamp1(r.c[1]), clamp1(r.c[2])};
}

} // namespace obc::rfx
