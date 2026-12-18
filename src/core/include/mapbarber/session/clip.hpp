// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#pragma once

#include <Eigen/Core>
#include <array>

namespace mapbarber::session {

// What is shown: a range of coordinates, and one side of a plane. Hidden points
// and voxels are neither selected nor changed.
struct Clip {
    Eigen::Vector3d low = Eigen::Vector3d::Constant(-1e6), high = Eigen::Vector3d::Constant(1e6);
    bool sliced = false;
    int axis = 2;
    double position = 0;                                 // of the plane on that axis
    bool below = true;                                   // which side stays
    std::array<double, 2> tilt{};                        // degrees about the two other axes, around `centre`
    Eigen::Vector3d centre = Eigen::Vector3d::Zero();

    enum class Side { Out, In, Cross };
    bool everything() const noexcept;
    Eigen::Vector3d normal() const noexcept;
    bool keeps(const Eigen::Vector3d& point) const noexcept;
    Side side(const Eigen::Vector3d& first, const Eigen::Vector3d& last) const noexcept;  // of a box of points
    bool operator==(const Clip&) const = default;
};

}  // namespace mapbarber::session
