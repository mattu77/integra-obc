#include "Ltc.h"

#include "Environment.h"

#include <QDataStream>
#include <QFile>
#include <QFloat16>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

namespace obc::render {

namespace {

constexpr double MinAlpha = 0.002; // scene.frag: a = max(r², 0.002)
constexpr int FitSamples = 48;     // per axis, per sampling strategy
constexpr quint32 TableMagic = 0x3143544C; // "LTC1"

double alphaOf(double roughness)
{
    return std::max(roughness * roughness, MinAlpha);
}

// The lobe f·cos of scene.frag (R4M§2.2) and the pdf of sampling l through
// the GGX half vector, for V = (√(1 − nv²), 0, nv), N = +z.
double brdf(double nv, double alpha, const Vec3d &l, double *pdf)
{
    *pdf = 0;
    const double nl = l.z;
    if (nl <= 0)
        return 0;
    const Vec3d V{std::sqrt(std::max(0.0, 1 - nv * nv)), 0, nv};
    const Vec3d H = (V + l).normalized();
    const double nh = std::max(H.z, 0.0), vh = std::max(dot(V, H), 1e-9);
    const double a2 = alpha * alpha, dd = nh * nh * (a2 - 1) + 1;
    const double D = a2 / (Pi * dd * dd);
    const double k = alpha / 2;
    const double g1l = nl / (nl * (1 - k) + k), g1v = nv / (nv * (1 - k) + k);
    *pdf = D * nh / (4 * vh);
    return D * g1l * g1v / (4 * nv);
}

Vec3d sampleGgx(double nv, double alpha, double u1, double u2)
{
    const Vec3d V{std::sqrt(std::max(0.0, 1 - nv * nv)), 0, nv};
    const double a2 = alpha * alpha;
    const double phi = 2 * Pi * u2;
    const double cosT = std::sqrt((1 - u1) / (1 + (a2 - 1) * u1)), sinT = std::sqrt(std::max(0.0, 1 - cosT * cosT));
    const Vec3d H{sinT * std::cos(phi), sinT * std::sin(phi), cosT};
    return H * (2 * dot(V, H)) - V;
}

// M = B·S with B = (X Y Z) the frame of the lobe's mean direction and
// S = ((m11 0 m13) (0 m22 0) (0 0 1)); rows of 3 × 3 matrices.
struct Mat3 {
    double m[3][3]{};
    Vec3d operator*(const Vec3d &v) const
    {
        return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
    }
};

struct Ltc {
    Mat3 M, Minv;
    double detMinv = 1, magnitude = 1;

    void set(const Vec3d &Z, const std::array<double, 3> &p)
    {
        const Vec3d Y{0, 1, 0}, X = cross(Y, Z);
        const double s[3][3] = {{p[0], 0, p[2]}, {0, p[1], 0}, {0, 0, 1}};
        const Vec3d cols[3] = {X, Y, Z};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                double v = 0;
                for (int k = 0; k < 3; ++k)
                    v += cols[k][r] * s[k][c];
                M.m[r][c] = v;
            }
        // Minv = S⁻¹ Bᵀ.
        const double si[3][3] = {{1 / p[0], 0, -p[2] / p[0]}, {0, 1 / p[1], 0}, {0, 0, 1}};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                double v = 0;
                for (int k = 0; k < 3; ++k)
                    v += si[r][k] * cols[k][c];
                Minv.m[r][c] = v;
            }
        detMinv = 1 / std::fabs(p[0] * p[1]);
    }
    double eval(const Vec3d &l) const
    {
        const Vec3d o = Minv * l;
        const double len = o.length();
        if (len <= 0)
            return 0;
        const double z = o.z / len;
        return z <= 0 ? 0 : magnitude * z / Pi * detMinv / (len * len * len);
    }
    Vec3d sample(double u1, double u2) const
    {
        const double r = std::sqrt(u1), phi = 2 * Pi * u2;
        return (M * Vec3d{r * std::cos(phi), r * std::sin(phi), std::sqrt(std::max(0.0, 1 - u1))}).normalized();
    }
};

// Heitz et al.'s fit error: |f − ltc|³ over both strategies' samples, MIS-weighted.
double fitError(const Ltc &ltc, double nv, double alpha)
{
    double err = 0;
    for (int j = 0; j < FitSamples; ++j)
        for (int i = 0; i < FitSamples; ++i) {
            const double u1 = (i + 0.5) / FitSamples, u2 = (j + 0.5) / FitSamples;
            {
                const Vec3d l = ltc.sample(u1, u2);
                double pdfB = 0;
                const double fb = brdf(nv, alpha, l, &pdfB), fl = ltc.eval(l);
                const double pdfL = fl / ltc.magnitude, d = std::fabs(fb - fl);
                if (pdfL + pdfB > 0)
                    err += d * d * d / (pdfL + pdfB);
            }
            {
                const Vec3d l = sampleGgx(nv, alpha, u1, u2);
                double pdfB = 0;
                const double fb = brdf(nv, alpha, l, &pdfB), fl = ltc.eval(l);
                const double pdfL = fl / ltc.magnitude, d = std::fabs(fb - fl);
                if (pdfL + pdfB > 0)
                    err += d * d * d / (pdfL + pdfB);
            }
        }
    return err / (2.0 * FitSamples * FitSamples);
}

// Nelder–Mead on 3 parameters.
template<typename F>
std::array<double, 3> nelderMead(F f, std::array<double, 3> start, double delta, double *best, int iterations = 400)
{
    using P = std::array<double, 3>;
    std::array<P, 4> s;
    std::array<double, 4> v;
    for (int i = 0; i < 4; ++i) {
        s[size_t(i)] = start;
        if (i > 0)
            s[size_t(i)][size_t(i - 1)] += delta;
        v[size_t(i)] = f(s[size_t(i)]);
    }
    auto comb = [](const P &a, const P &b, double t) { return P{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t}; };
    for (int it = 0; it < iterations; ++it) {
        std::array<int, 4> o{0, 1, 2, 3};
        std::sort(o.begin(), o.end(), [&](int a, int b) { return v[size_t(a)] < v[size_t(b)]; });
        std::array<P, 4> s2;
        std::array<double, 4> v2;
        for (int i = 0; i < 4; ++i)
            s2[size_t(i)] = s[size_t(o[size_t(i)])], v2[size_t(i)] = v[size_t(o[size_t(i)])];
        s = s2, v = v2;
        if (std::fabs(v[3] - v[0]) <= 1e-12 * (std::fabs(v[0]) + 1e-30))
            break;
        P c{0, 0, 0};
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k)
                c[size_t(k)] += s[size_t(i)][size_t(k)] / 3;
        const P r = comb(c, s[3], -1);
        const double fr = f(r);
        if (fr < v[0]) {
            const P e = comb(c, s[3], -2);
            const double fe = f(e);
            if (fe < fr)
                s[3] = e, v[3] = fe;
            else
                s[3] = r, v[3] = fr;
        } else if (fr < v[2]) {
            s[3] = r, v[3] = fr;
        } else {
            const P k = fr < v[3] ? comb(c, r, 0.5) : comb(c, s[3], 0.5);
            const double fk = f(k);
            if (fk < std::min(fr, v[3])) {
                s[3] = k, v[3] = fk;
            } else {
                for (int i = 1; i < 4; ++i) {
                    s[size_t(i)] = comb(s[0], s[size_t(i)], 0.5);
                    v[size_t(i)] = f(s[size_t(i)]);
                }
            }
        }
    }
    int b = 0;
    for (int i = 1; i < 4; ++i)
        if (v[size_t(i)] < v[size_t(b)])
            b = i;
    *best = v[size_t(b)];
    return s[size_t(b)];
}

// The magnitude ∫ f·cos dω and the mean direction of the lobe (importance sampled).
double lobe(double nv, double alpha, Vec3d *mean)
{
    constexpr int N = 256;
    double magnitude = 0;
    *mean = {};
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const Vec3d l = sampleGgx(nv, alpha, (i + 0.5) / N, (j + 0.5) / N);
            double pdf = 0;
            const double f = brdf(nv, alpha, l, &pdf);
            if (pdf <= 0)
                continue;
            magnitude += f / pdf;
            *mean += l * (f / pdf);
        }
    return magnitude / (double(N) * N);
}

} // namespace

double ltcBrdf(double nv, double roughness, const Vec3d &l)
{
    double pdf = 0;
    return brdf(nv, alphaOf(roughness), l, &pdf);
}

double ltcEvaluate(const LtcCell &cell, const Vec3d &l)
{
    // The shader's form: M⁻¹ up to scale; the density's normalisation follows from the determinant.
    const auto &m = cell.inverse;
    const Vec3d o{m[0] * l.x + m[1] * l.z, l.y, m[2] * l.x + m[3] * l.z};
    const double len = o.length(), det = std::fabs(m[0] * m[3] - m[1] * m[2]);
    if (len <= 0 || o.z <= 0)
        return 0;
    return cell.magnitude * (o.z / len) / Pi * det / (len * len * len);
}

double ltcMagnitude(double nv, double roughness)
{
    Vec3d mean;
    return lobe(nv, alphaOf(roughness), &mean);
}

LtcFit fitLtc(double nv, double roughness, const std::array<double, 3> &start)
{
    const double alpha = alphaOf(roughness);
    Vec3d mean;
    const double magnitude = lobe(nv, alpha, &mean);
    mean.y = 0;
    const Vec3d Z = mean.length() > 0 ? mean.normalized() : Vec3d{0, 0, 1};

    Ltc ltc;
    ltc.magnitude = std::max(magnitude, 1e-9);
    auto error = [&](const std::array<double, 3> &p) {
        if (p[0] <= 1e-5 || p[1] <= 1e-5)
            return 1e30;
        ltc.set(Z, p);
        return fitError(ltc, nv, alpha);
    };
    LtcFit out;
    out.params = nelderMead(error, start, 0.05 * std::max(start[0], 1e-3), &out.error);
    ltc.set(Z, out.params);
    // M⁻¹ divided by its middle entry (1/m22): rows (m00 0 m02) (0 1 0) (m20 0 m22).
    const double s = 1 / ltc.Minv.m[1][1];
    out.cell.inverse = {float(ltc.Minv.m[0][0] * s), float(ltc.Minv.m[0][2] * s), float(ltc.Minv.m[2][0] * s), float(ltc.Minv.m[2][2] * s)};
    out.cell.magnitude = float(magnitude);
    return out;
}

std::vector<LtcCell> fitLtcTable()
{
    // Per roughness row from the rough end (Heitz et al.): normal incidence
    // seeded by the rougher row (serially, cheap against the rest), then
    // towards grazing seeded by the neighbour, the rows in parallel.
    std::vector<LtcCell> table(size_t(DfgSize) * DfgSize);
    auto nvOf = [](int x) {
        const double u = double(x) / (DfgSize - 1);
        return std::max(1 - u * u, 1e-3);
    };
    std::array<double, 3> seed{1, 1, 0};
    std::vector<std::array<double, 3>> rowSeed(DfgSize);
    for (int y = DfgSize - 1; y >= 0; --y) {
        const double r = (y + 0.5) / DfgSize, a = alphaOf(r);
        if (y == DfgSize - 1)
            seed = {a, a, 0};
        const LtcFit f = fitLtc(nvOf(0), r, seed);
        rowSeed[size_t(y)] = seed = f.params;
        table[size_t(y) * DfgSize].inverse = f.cell.inverse;
    }
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, 32);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (int y = next++; y < DfgSize; y = next++) {
                const double r = (y + 0.5) / DfgSize;
                std::array<double, 3> p = rowSeed[size_t(y)];
                for (int x = 1; x < DfgSize; ++x) {
                    const LtcFit f = fitLtc(nvOf(x), r, p);
                    p = f.params;
                    table[size_t(y) * DfgSize + size_t(x)].inverse = f.cell.inverse;
                }
                for (int x = 0; x < DfgSize; ++x)
                    table[size_t(y) * DfgSize + size_t(x)].magnitude = float(ltcMagnitude((x + 0.5) / DfgSize, r));
            }
        });
    for (std::thread &t : pool)
        t.join();
    return table;
}

QByteArray serializeLtcTable(const std::vector<LtcCell> &table)
{
    QByteArray out;
    QDataStream s(&out, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s.setFloatingPointPrecision(QDataStream::SinglePrecision);
    s << TableMagic << quint32(DfgSize);
    for (const LtcCell &c : table)
        s << c.inverse[0] << c.inverse[1] << c.inverse[2] << c.inverse[3] << c.magnitude;
    return out;
}

const std::vector<LtcCell> &ltcTable()
{
    static const std::vector<LtcCell> table = [] {
        std::vector<LtcCell> t(size_t(DfgSize) * DfgSize);
        QFile f(QStringLiteral(":/obcrender/data/ltc_ggx.bin"));
        if (!f.open(QIODevice::ReadOnly))
            return t;
        QDataStream s(&f);
        s.setByteOrder(QDataStream::LittleEndian);
        s.setFloatingPointPrecision(QDataStream::SinglePrecision);
        quint32 magic = 0, size = 0;
        s >> magic >> size;
        if (magic != TableMagic || size != quint32(DfgSize))
            return t;
        for (LtcCell &c : t)
            s >> c.inverse[0] >> c.inverse[1] >> c.inverse[2] >> c.inverse[3] >> c.magnitude;
        if (s.status() != QDataStream::Ok)
            t.assign(t.size(), LtcCell{});
        return t;
    }();
    return table;
}

QByteArray dfgLtcTable()
{
    static const QByteArray table = [] {
        const QByteArray dfg = dfgTable();
        const std::vector<LtcCell> &ltc = ltcTable();
        QByteArray t(dfg.size() * 2, '\0');
        std::memcpy(t.data(), dfg.constData(), size_t(dfg.size()));
        auto *p = reinterpret_cast<qfloat16 *>(t.data());
        const qsizetype cells = qsizetype(DfgSize) * DfgSize;
        for (qsizetype i = 0; i < cells; ++i) {
            const LtcCell &c = ltc[size_t(i)];
            p[i * 4 + 2] = qfloat16(c.magnitude);
            qfloat16 *o = p + (cells + i) * 4;
            for (int k = 0; k < 4; ++k)
                o[k] = qfloat16(c.inverse[size_t(k)]);
        }
        return t;
    }();
    return table;
}

} // namespace obc::render
