// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Point filters of the point cloud editor (cloud.py): they only select; the editor removes what they find.
#pragma once

#include "mapbarber/algo/points.hpp"

namespace mapbarber::algo {

// Points whose mean distance to their `neighbours` nearest is above the mean of all by `ratio` standard deviations.
Indices statistical_outliers(Xyz xyz, std::size_t neighbours = 16, double ratio = 2.0);
// Points with fewer than `minimum` other points within `radius`.
Indices sparse_points(Xyz xyz, double radius = 0.1, std::size_t minimum = 4);
// Every point except the first one in each cubic cell of size `leaf` (what thinning removes).
Indices downsample_surplus(Xyz xyz, double leaf);

}  // namespace mapbarber::algo
