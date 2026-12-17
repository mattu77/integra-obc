#include "Shading.h"

#include <QColor>

#include <algorithm>
#include <cmath>
#include <limits>

namespace obc::render {

Color4 classicLit(const MaterialInfo &m, const QList<SceneLightInfo> &lights, const Vec3d &worldPos,
                  const Vec3d &worldNormal, const Vec3d &toViewer)
{
    const Vec3d n = worldNormal.normalized(), v = toViewer.normalized();
    double c[3];
    for (int i = 0; i < 3; ++i)
        c[i] = m.emission[size_t(i)] + 0.2 * m.ambient[size_t(i)]; // global ambient 0.2 (RM§2)
    for (const SceneLightInfo &l : lights) {
        Vec3d L;
        double spot = 1;
        if (l.type == SceneLightInfo::Infinite) {
            L = (-l.direction).normalized();
        } else {
            L = (l.position - worldPos).normalized();
            if (l.type == SceneLightInfo::Spot) {
                const double cosAngle = dot(-L, l.direction.normalized());
                const double cutoff = std::min(l.cutoff, 90.0);
                spot = cosAngle >= std::cos(radians(cutoff)) ? std::pow(std::max(0.0, cosAngle), l.exponent) : 0.0;
            }
        }
        const double nl = dot(n, L);
        if (nl <= 0)
            continue;
        const Vec3d h = (L + v).normalized();
        const double nh = std::max(0.0, dot(n, h));
        const double specular = m.shininess > 0 ? std::pow(nh, m.shininess) : 1.0;
        for (int i = 0; i < 3; ++i)
            c[i] += spot * l.diffuse[size_t(i)] * (m.diffuse[size_t(i)] * nl + m.specular[size_t(i)] * specular);
    }
    return {std::clamp(c[0], 0.0, 1.0), std::clamp(c[1], 0.0, 1.0), std::clamp(c[2], 0.0, 1.0), 1.0};
}

Color4 classicUnlit(const MaterialInfo &m)
{
    Color4 c;
    for (int i = 0; i < 3; ++i)
        c[size_t(i)] = std::clamp(m.unlit ? (*m.unlit)[size_t(i)] : std::max(m.diffuse[size_t(i)], 0.2 * m.ambient[size_t(i)]), 0.0, 1.0);
    c[3] = 1;
    return c;
}

double v4Encode(double linear)
{
    return std::pow(std::clamp(linear, 0.0, 1.0), 1.0 / V4Gamma);
}

double v4Decode(double encoded)
{
    return std::pow(std::clamp(encoded, 0.0, 1.0), V4Gamma);
}

namespace {
// IEEE binary16 bits → value (the table is indexed by the half's bits).
double halfToDouble(quint16 b)
{
    const int sign = (b >> 15) & 1, exponent = (b >> 10) & 31, mantissa = b & 1023;
    double v;
    if (exponent == 0)
        v = std::ldexp(double(mantissa), -24);
    else if (exponent == 31)
        v = mantissa ? std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::infinity();
    else
        v = std::ldexp(1.0 + mantissa / 1024.0, exponent - 15);
    return sign ? -v : v;
}
} // namespace

QImage v4EncodeTable()
{
    QImage lut(256, 256, QImage::Format_RGBA8888);
    for (int y = 0; y < 256; ++y) {
        uchar *line = lut.scanLine(y);
        for (int x = 0; x < 256; ++x) {
            const quint16 bits = quint16(y * 256 + x);
            double c = halfToDouble(bits);
            if (!std::isfinite(c))
                c = 0; // NaN / inf patterns never occur in a frame; keep the table defined
            line[4 * x + 0] = uchar(std::lround(255.0 * v4Encode(c)));
            line[4 * x + 1] = uchar(std::lround(255.0 * std::clamp(c, 0.0, 1.0)));
            line[4 * x + 2] = 0;
            line[4 * x + 3] = 255;
        }
    }
    return lut;
}


} // namespace obc::render
