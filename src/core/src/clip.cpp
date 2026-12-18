// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/session/clip.hpp"

#include <algorithm>
#include <cmath>

namespace mapbarber::session {

namespace {
constexpr double kRange = 1e6, kDegree = 3.14159265358979323846 / 180.0;
}

bool Clip::everything() const noexcept { return !sliced && (low.array() <= -kRange).all() && (high.array() >= kRange).all(); }

Eigen::Vector3d Clip::normal() const noexcept {  // gizmo.plane_normal
    Eigen::Vector3d out = Eigen::Vector3d::Unit(axis);
    const int about[2] = {axis == 0 ? 1 : 0, axis == 2 ? 1 : 2};
    for (std::size_t k = 0; k < 2; ++k) {
        const double c = std::cos(tilt[k] * kDegree), s = std::sin(tilt[k] * kDegree);
        const int i = about[k] == 0 ? 1 : 0, j = about[k] == 2 ? 1 : 2;
        const double a = out[i], b = out[j];
        out[i] = c * a - s * b, out[j] = s * a + c * b;
    }
    return out;
}

bool Clip::keeps(const Eigen::Vector3d& p) const noexcept {
    if (!((p.array() >= low.array()).all() && (p.array() <= high.array()).all())) return false;
    if (!sliced) return true;
    Eigen::Vector3d pivot = centre;
    pivot[axis] = position;
    const double distance = (p - pivot).dot(normal());
    return below ? distance <= 1e-9 : distance >= -1e-9;
}

Clip::Side Clip::side(const Eigen::Vector3d& first, const Eigen::Vector3d& last) const noexcept {
    if (everything()) return Side::In;
    bool out = (last.array() < low.array()).any() || (first.array() > high.array()).any();
    bool in = (first.array() >= low.array()).all() && (last.array() <= high.array()).all();
    if (sliced) {
        Eigen::Vector3d pivot = centre;
        pivot[axis] = position;
        const Eigen::Vector3d n = normal();
        const double middle = ((first + last) / 2 - pivot).dot(n), reach = n.cwiseAbs().dot((last - first) / 2);
        const double nearest = (below ? middle : -middle) - reach, farthest = (below ? middle : -middle) + reach;
        out = out || nearest > 1e-9, in = in && farthest <= 1e-9;
    }
    return out ? Side::Out : in ? Side::In : Side::Cross;
}

}  // namespace mapbarber::session
