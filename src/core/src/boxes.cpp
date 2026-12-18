// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/labels/boxes.hpp"

#include <Eigen/Dense>

namespace mapbarber::labels {

std::array<std::array<double, 3>, 8> corners(const Box& box) {
    std::array<std::array<double, 3>, 8> out{};
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
    std::size_t i = 0;
    for (const double sz : {-1.0, 1.0})
        for (int k = 0; k < 4; ++k, ++i) {
            const double x = sx[k] * box.size[0] / 2, y = sy[k] * box.size[1] / 2, z = sz * box.size[2] / 2;
            out[i] = {c * x - s * y + box.center[0], s * x + c * y + box.center[1], z + box.center[2]};
        }
    return out;
}

Box moved(Box box, const Eigen::Matrix4d& pose) {
    const Eigen::Matrix3d turn = pose.block<3, 3>(0, 0);
    const Eigen::Vector3d centre = turn * Eigen::Vector3d(box.center[0], box.center[1], box.center[2]) + pose.block<3, 1>(0, 3);
    const Eigen::Vector3d heading = turn * Eigen::Vector3d(std::cos(box.yaw), std::sin(box.yaw), 0.0);
    box.center = {centre[0], centre[1], centre[2]};
    box.yaw = std::atan2(heading[1], heading[0]);
    return box;
}

Eigen::Matrix3d quaternion_matrix(double w, double x, double y, double z) {
    double norm = std::sqrt(w * w + x * x + y * y + z * z);
    if (norm == 0) norm = 1.0;
    w /= norm, x /= norm, y /= norm, z /= norm;
    Eigen::Matrix3d m;
    m << 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
         2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
         2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y);
    return m;
}

std::array<double, 4> matrix_quaternion(const Eigen::Matrix3d& m) {
    const double trace = m(0, 0) + m(1, 1) + m(2, 2);
    std::array<double, 4> q;
    if (trace > 0) {
        const double s = 2.0 * std::sqrt(trace + 1.0);
        q = {0.25 * s, (m(2, 1) - m(1, 2)) / s, (m(0, 2) - m(2, 0)) / s, (m(1, 0) - m(0, 1)) / s};
    } else if (m(0, 0) > m(1, 1) && m(0, 0) > m(2, 2)) {
        const double s = 2.0 * std::sqrt(1.0 + m(0, 0) - m(1, 1) - m(2, 2));
        q = {(m(2, 1) - m(1, 2)) / s, 0.25 * s, (m(0, 1) + m(1, 0)) / s, (m(0, 2) + m(2, 0)) / s};
    } else if (m(1, 1) > m(2, 2)) {
        const double s = 2.0 * std::sqrt(1.0 + m(1, 1) - m(0, 0) - m(2, 2));
        q = {(m(0, 2) - m(2, 0)) / s, (m(0, 1) + m(1, 0)) / s, 0.25 * s, (m(1, 2) + m(2, 1)) / s};
    } else {
        const double s = 2.0 * std::sqrt(1.0 + m(2, 2) - m(0, 0) - m(1, 1));
        q = {(m(1, 0) - m(0, 1)) / s, (m(0, 2) + m(2, 0)) / s, (m(1, 2) + m(2, 1)) / s, 0.25 * s};
    }
    if (q[0] < 0)
        for (auto& v : q) v = -v;
    return q;
}

Eigen::Matrix4d rigid(const Eigen::Matrix3d& rotation, const Eigen::Vector3d& translation) {
    Eigen::Matrix4d out = Eigen::Matrix4d::Identity();
    out.block<3, 3>(0, 0) = rotation;
    out.block<3, 1>(0, 3) = translation;
    return out;
}

}  // namespace mapbarber::labels
