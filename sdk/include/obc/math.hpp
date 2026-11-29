// OBC Plugin SDK: scalar maths of the host (SKA§12.1 obc::math), a copy of the
// renderer's double-precision vector / matrix functions with the same
// expression order, so plugins moved out of the renderer compute bit-identical
// results (SKM§3.3). Column vectors, column-major storage, angles in degrees.
// Header-only, no Qt.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace obc::math {

constexpr double Pi = 3.14159265358979323846;
inline double radians(double deg) { return deg * Pi / 180.0; }
inline double degrees(double rad) { return rad * 180.0 / Pi; }

struct Vec3 {
    double x = 0, y = 0, z = 0;

    Vec3 operator+(const Vec3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3 &operator+=(const Vec3 &o)
    {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
    bool operator==(const Vec3 &o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const Vec3 &o) const { return !(*this == o); }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    double length() const { return std::sqrt(x * x + y * y + z * z); }
    Vec3 normalized() const
    {
        const double l = length();
        return l > 0 ? *this / l : Vec3{};
    }
};

inline double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Mat4 {
    std::array<double, 16> m{}; // m[col * 4 + row]

    double &at(int row, int col) { return m[std::size_t(col * 4 + row)]; }
    double at(int row, int col) const { return m[std::size_t(col * 4 + row)]; }

    static Mat4 identity()
    {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            r.at(i, i) = 1;
        return r;
    }
    static Mat4 translation(const Vec3 &t)
    {
        Mat4 r = identity();
        r.at(0, 3) = t.x;
        r.at(1, 3) = t.y;
        r.at(2, 3) = t.z;
        return r;
    }
    static Mat4 scaling(const Vec3 &s)
    {
        Mat4 r = identity();
        r.at(0, 0) = s.x;
        r.at(1, 1) = s.y;
        r.at(2, 2) = s.z;
        return r;
    }
    static Mat4 rotationX(double deg)
    {
        const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
        Mat4 r = identity();
        r.at(1, 1) = c;
        r.at(1, 2) = -s;
        r.at(2, 1) = s;
        r.at(2, 2) = c;
        return r;
    }
    static Mat4 rotationY(double deg)
    {
        const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
        Mat4 r = identity();
        r.at(0, 0) = c;
        r.at(0, 2) = s;
        r.at(2, 0) = -s;
        r.at(2, 2) = c;
        return r;
    }
    static Mat4 rotationZ(double deg)
    {
        const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
        Mat4 r = identity();
        r.at(0, 0) = c;
        r.at(0, 1) = -s;
        r.at(1, 0) = s;
        r.at(1, 1) = c;
        return r;
    }

    Mat4 operator*(const Mat4 &o) const
    {
        Mat4 r;
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 4; ++col) {
                double s = 0;
                for (int k = 0; k < 4; ++k)
                    s += at(row, k) * o.at(k, col);
                r.at(row, col) = s;
            }
        return r;
    }
    std::array<double, 4> mapPoint4(const Vec3 &p) const
    {
        std::array<double, 4> r{};
        for (int row = 0; row < 4; ++row)
            r[std::size_t(row)] = at(row, 0) * p.x + at(row, 1) * p.y + at(row, 2) * p.z + at(row, 3);
        return r;
    }
    Vec3 mapPoint(const Vec3 &p) const
    {
        const auto r = mapPoint4(p);
        if (r[3] != 1.0 && r[3] != 0.0)
            return {r[0] / r[3], r[1] / r[3], r[2] / r[3]};
        return {r[0], r[1], r[2]};
    }
    Vec3 mapVector(const Vec3 &v) const
    {
        return {at(0, 0) * v.x + at(0, 1) * v.y + at(0, 2) * v.z, at(1, 0) * v.x + at(1, 1) * v.y + at(1, 2) * v.z,
                at(2, 0) * v.x + at(2, 1) * v.y + at(2, 2) * v.z};
    }
};

// Container rotation order (the file's 034E field): R = R_a·R_b·R_c for the order "abc".
enum class RotationOrder { XYZ = 0, ZYX = 1, ZXY = 2, YXZ = 3, YZX = 4, XZY = 5 };

inline Mat4 rotationMatrix(const Vec3 &rot, RotationOrder order)
{
    const Mat4 x = Mat4::rotationX(rot.x), y = Mat4::rotationY(rot.y), z = Mat4::rotationZ(rot.z);
    switch (order) {
    case RotationOrder::XYZ: return x * y * z;
    case RotationOrder::ZYX: return z * y * x;
    case RotationOrder::ZXY: return z * x * y;
    case RotationOrder::YXZ: return y * x * z;
    case RotationOrder::YZX: return y * z * x;
    case RotationOrder::XZY: return x * z * y;
    }
    return x * y * z;
}

} // namespace obc::math
