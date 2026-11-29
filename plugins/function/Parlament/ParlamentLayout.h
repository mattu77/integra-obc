// The Parlament seat layout (specs/plugins/b2-tools.md PB2T§3), shared by the module and its
// unit test. No Qt.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace obc::parlament {

struct Seat {
    double x = 0, y = 0, rotation = 0; // rotation about z, degrees
    double angle = 0;
    int row = 0;
};

inline std::vector<Seat> layout(int count, int rows, double inRad, double outRad, double start, double end)
{
    std::vector<Seat> out;
    count = std::max(1, count);
    rows = std::max(1, rows);
    std::vector<double> rho(static_cast<size_t>(rows));
    double sum = 0;
    for (int r = 0; r < rows; ++r) {
        rho[size_t(r)] = inRad + r * (outRad - inRad) / rows;
        sum += rho[size_t(r)];
    }
    std::vector<int> n(static_cast<size_t>(rows), 0);
    int rest = count;
    for (int r = 1; r < rows; ++r) {
        n[size_t(r)] = sum > 0 ? int(std::floor(count * rho[size_t(r)] / sum)) : 0;
        rest -= n[size_t(r)];
    }
    n[0] = std::max(0, rest);
    const double pi = 3.14159265358979323846;
    for (int r = 0; r < rows; ++r) {
        for (int j = 0; j < n[size_t(r)]; ++j) {
            const double a = n[size_t(r)] == 1 ? (start + end) / 2 : start + j * (end - start) / (n[size_t(r)] - 1);
            Seat s;
            s.angle = a;
            s.row = r;
            s.x = rho[size_t(r)] * std::sin(a * pi / 180);
            s.y = rho[size_t(r)] * std::cos(a * pi / 180);
            s.rotation = -a;
            out.push_back(s);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Seat &a, const Seat &b) {
        if (std::abs(a.angle - b.angle) > 1e-9)
            return a.angle < b.angle;
        return a.row < b.row;
    });
    return out;
}

} // namespace obc::parlament
