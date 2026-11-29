// Small double-precision vector/matrix types for the scene evaluator (the
// GPU side gets float copies). Column vectors, column-major storage, angles in
// degrees, right-handed rotations (specs/render/camera.md §1, cited RC§n).
#pragma once

#include <QMatrix4x4>

#include <array>
#include <cmath>

namespace obc::render {

constexpr double Pi = 3.14159265358979323846;
inline double radians(double deg) { return deg * Pi / 180.0; }
inline double degrees(double rad) { return rad * 180.0 / Pi; }

struct Vec3d {
    double x = 0, y = 0, z = 0;

    Vec3d operator+(const Vec3d &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator-(const Vec3d &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3d operator-() const { return {-x, -y, -z}; }
    Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3d operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3d &operator+=(const Vec3d &o) { x += o.x; y += o.y; z += o.z; return *this; }
    bool operator==(const Vec3d &o) const = default;
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    double length() const { return std::sqrt(x * x + y * y + z * z); }
    Vec3d normalized() const
    {
        const double l = length();
        return l > 0 ? *this / l : Vec3d{};
    }
};

inline double dot(const Vec3d &a, const Vec3d &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3d cross(const Vec3d &a, const Vec3d &b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

struct Mat4d {
    std::array<double, 16> m{}; // m[col * 4 + row]

    double &at(int row, int col) { return m[size_t(col * 4 + row)]; }
    double at(int row, int col) const { return m[size_t(col * 4 + row)]; }

    static Mat4d identity();
    static Mat4d translation(const Vec3d &t);
    static Mat4d scaling(const Vec3d &s);
    static Mat4d rotationX(double deg);
    static Mat4d rotationY(double deg);
    static Mat4d rotationZ(double deg);

    Mat4d operator*(const Mat4d &o) const;
    Vec3d mapPoint(const Vec3d &p) const;  // w = 1, divided by w when w != 1
    Vec3d mapVector(const Vec3d &v) const; // w = 0
    // Clip-space product (x, y, z, w) of a point.
    std::array<double, 4> mapPoint4(const Vec3d &p) const;
    Mat4d inverted(bool *ok = nullptr) const;
    Mat4d transposed() const;
    QMatrix4x4 toQMatrix() const;
};

// Container rotation order (scene-graph.md §1, file field 034E).
enum class RotationOrder { XYZ = 0, ZYX = 1, ZXY = 2, YXZ = 3, YZX = 4, XZY = 5 };

// R = R_a·R_b·R_c for the order "abc" (RG§1).
Mat4d rotationMatrix(const Vec3d &rotationDeg, RotationOrder order);
// M_local = T(position)·R·S(scaling)·T(f), f = the stored centre 0290 (RG§1).
Mat4d localMatrix(const Vec3d &position, const Vec3d &rotationDeg, const Vec3d &scaling, const Vec3d &center,
                  RotationOrder order);

} // namespace obc::render
