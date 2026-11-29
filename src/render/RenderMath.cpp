#include "RenderMath.h"

namespace obc::render {

Mat4d Mat4d::identity()
{
    Mat4d r;
    for (int i = 0; i < 4; ++i)
        r.at(i, i) = 1;
    return r;
}

Mat4d Mat4d::translation(const Vec3d &t)
{
    Mat4d r = identity();
    r.at(0, 3) = t.x;
    r.at(1, 3) = t.y;
    r.at(2, 3) = t.z;
    return r;
}

Mat4d Mat4d::scaling(const Vec3d &s)
{
    Mat4d r = identity();
    r.at(0, 0) = s.x;
    r.at(1, 1) = s.y;
    r.at(2, 2) = s.z;
    return r;
}

Mat4d Mat4d::rotationX(double deg)
{
    const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
    Mat4d r = identity();
    r.at(1, 1) = c;
    r.at(1, 2) = -s;
    r.at(2, 1) = s;
    r.at(2, 2) = c;
    return r;
}

Mat4d Mat4d::rotationY(double deg)
{
    const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
    Mat4d r = identity();
    r.at(0, 0) = c;
    r.at(0, 2) = s;
    r.at(2, 0) = -s;
    r.at(2, 2) = c;
    return r;
}

Mat4d Mat4d::rotationZ(double deg)
{
    const double c = std::cos(radians(deg)), s = std::sin(radians(deg));
    Mat4d r = identity();
    r.at(0, 0) = c;
    r.at(0, 1) = -s;
    r.at(1, 0) = s;
    r.at(1, 1) = c;
    return r;
}

Mat4d Mat4d::operator*(const Mat4d &o) const
{
    Mat4d r;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += at(row, k) * o.at(k, col);
            r.at(row, col) = s;
        }
    return r;
}

std::array<double, 4> Mat4d::mapPoint4(const Vec3d &p) const
{
    std::array<double, 4> r{};
    for (int row = 0; row < 4; ++row)
        r[size_t(row)] = at(row, 0) * p.x + at(row, 1) * p.y + at(row, 2) * p.z + at(row, 3);
    return r;
}

Vec3d Mat4d::mapPoint(const Vec3d &p) const
{
    const auto r = mapPoint4(p);
    if (r[3] != 1.0 && r[3] != 0.0)
        return {r[0] / r[3], r[1] / r[3], r[2] / r[3]};
    return {r[0], r[1], r[2]};
}

Vec3d Mat4d::mapVector(const Vec3d &v) const
{
    return {at(0, 0) * v.x + at(0, 1) * v.y + at(0, 2) * v.z, at(1, 0) * v.x + at(1, 1) * v.y + at(1, 2) * v.z,
            at(2, 0) * v.x + at(2, 1) * v.y + at(2, 2) * v.z};
}

Mat4d Mat4d::transposed() const
{
    Mat4d r;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            r.at(row, col) = at(col, row);
    return r;
}

// Gauss-Jordan with partial pivoting.
Mat4d Mat4d::inverted(bool *ok) const
{
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 8; ++c)
            a[r][c] = c < 4 ? at(r, c) : (c - 4 == r ? 1.0 : 0.0);
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 4; ++r)
            if (std::abs(a[r][col]) > std::abs(a[pivot][col]))
                pivot = r;
        if (std::abs(a[pivot][col]) < 1e-300) {
            if (ok)
                *ok = false;
            return identity();
        }
        if (pivot != col)
            for (int c = 0; c < 8; ++c)
                std::swap(a[pivot][c], a[col][c]);
        const double d = a[col][col];
        for (int c = 0; c < 8; ++c)
            a[col][c] /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == col)
                continue;
            const double f = a[r][col];
            if (f != 0)
                for (int c = 0; c < 8; ++c)
                    a[r][c] -= f * a[col][c];
        }
    }
    Mat4d inv;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            inv.at(r, c) = a[r][c + 4];
    if (ok)
        *ok = true;
    return inv;
}

QMatrix4x4 Mat4d::toQMatrix() const
{
    QMatrix4x4 q;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            q(r, c) = float(at(r, c));
    return q;
}

Mat4d rotationMatrix(const Vec3d &rot, RotationOrder order)
{
    const Mat4d x = Mat4d::rotationX(rot.x), y = Mat4d::rotationY(rot.y), z = Mat4d::rotationZ(rot.z);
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

Mat4d localMatrix(const Vec3d &position, const Vec3d &rotationDeg, const Vec3d &scaling, const Vec3d &center,
                  RotationOrder order)
{
    return Mat4d::translation(position) * rotationMatrix(rotationDeg, order) * Mat4d::scaling(scaling)
         * Mat4d::translation(center);
}

} // namespace obc::render
