// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The ground under a LiDAR cloud and the connected-object pick built on it (labels.height_above_ground,
// labels.ground and LabelTools._connected of the Python version).
#pragma once

#include <optional>

#include "mapbarber/algo/clusters.hpp"

namespace mapbarber::algo {

struct GroundSettings {
    double cell = 0.5;        // metres
    double slope = 15.0;      // degrees the ground may rise
    double tolerance = 0.15;  // metres above the surface that still count as ground
    double low_share = 0.05;
};

// Height of every point above the ground under it; NaN for points far below it (noise).
std::vector<double> height_above_ground(Xyz xyz, const GroundSettings& settings = {});
std::vector<bool> ground(Xyz xyz, const GroundSettings& settings = {});

struct SmartSettings {
    double clearance = 0.15;          // ground kept apart within this height
    double cell = 0.5, slope = 15.0;  // ground grid
    std::optional<double> bend = 30.0;  // stop at sharp bends (degrees); unset: distance only
    double gap = 0.10;
    double reach = 5.0;               // search radius around the click; wide surfaces are reach / 3 across
};
// Smart pick, "object" mode, on the points already gathered around the click (seed = the clicked point). `usable`:
// points that may be picked; the others still count as scenery, such as ground that is labeled already (empty: all).
// `groups`: the frame of each point, in runs; the ground is looked for in each frame on its own (empty: one frame).
Indices smart_pick_object(Xyz xyz, std::size_t seed, const SmartSettings& settings = {}, const std::vector<bool>& usable = {},
                          std::span<const std::size_t> groups = {});

}  // namespace mapbarber::algo
