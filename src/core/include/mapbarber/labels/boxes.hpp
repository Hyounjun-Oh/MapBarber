// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Geometry of upright 3D boxes (boxes.py of the Python version): corners, points inside, rotations of datasets.py.
#pragma once

#include <Eigen/Core>
#include <array>
#include <cmath>

#include "mapbarber/labels/box_io.hpp"

namespace mapbarber::labels {

// boxes.corners: the bottom four (counter-clockwise from +x+y), then the top four.
std::array<std::array<double, 3>, 8> corners(const Box& box);

// boxes.inside for one point: within half the size + 1e-9 along the box's own axes.
inline bool inside(const Box& box, double x, double y, double z) {
    const double ox = x - box.center[0], oy = y - box.center[1], oz = z - box.center[2];
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    const double along = c * ox + s * oy, across = -s * ox + c * oy;
    return std::abs(along) <= box.size[0] / 2 + 1e-9 && std::abs(across) <= box.size[1] / 2 + 1e-9 &&
           std::abs(oz) <= box.size[2] / 2 + 1e-9;
}

// boxes.moved: the box carried by a 4x4 pose (only the heading of the pose turns an upright box).
Box moved(Box box, const Eigen::Matrix4d& pose);

// datasets.quaternion_matrix (w x y z, normalised), matrix_quaternion (w >= 0), upright (yaw of the x axis), rigid.
Eigen::Matrix3d quaternion_matrix(double w, double x, double y, double z);
std::array<double, 4> matrix_quaternion(const Eigen::Matrix3d& m);
inline double upright(const Eigen::Matrix3d& rotation) { return std::atan2(rotation(1, 0), rotation(0, 0)); }
Eigen::Matrix4d rigid(const Eigen::Matrix3d& rotation, const Eigen::Vector3d& translation);

}  // namespace mapbarber::labels
