// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Upright 3D boxes fitted to an object's points (boxes.heading / body / fit of the Python version).
#pragma once

#include <optional>

#include "mapbarber/algo/clusters.hpp"

namespace mapbarber::algo {

// Yaw (radians, 0..pi/2) of the upright rectangle the ground-plane points sit against best; `flat` holds x y pairs.
double heading(std::span<const double> flat);
// Typical distance from a point to its nearest neighbour (sampled).
double spacing(Xyz xyz);
// Mask of the points that make up the body, without small groups apart or thin tails.
std::vector<bool> body(Xyz xyz, double gap);

struct FittedBox {
    std::array<double, 3> center{}, size{};  // length along the heading, width, height
    double yaw = 0;
    std::size_t points = 0;
    std::size_t stray = 0;  // points more than half a gap outside (robust fit only)
};
// With `gap`: fitted to the body and turned to the rectangle it sits against; else the principal-axis box.
FittedBox fit(Xyz xyz, std::optional<double> gap = std::nullopt);

}  // namespace mapbarber::algo
