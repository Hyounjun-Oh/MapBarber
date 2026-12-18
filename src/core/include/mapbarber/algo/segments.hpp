// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Segments: a cloud cut into small pieces that each lie on one object, so that labeling can go piece by piece
// instead of by a brush whose edge falls anywhere. Pieces are made of cubes of `voxel` metres joined where the
// surface runs on smoothly (and, when the points have colours, keeps its colour), by the graph cut of Felzenszwalb
// and Huttenlocher (2004): a join is made when the step between two pieces is no larger than the steps inside them,
// with a little more leave for small pieces (`scale`). A bend sharper than `angle` or a colour step larger than
// `colour` is never crossed, whatever the size of the pieces, and neither is a cube the surface folds in (`crease`):
// on a dense cloud the edges of objects. Pieces that stay smaller than `min_points` join a neighbour anyway.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "mapbarber/algo/points.hpp"

namespace mapbarber::algo {

struct SegmentSettings {
    double voxel = 0.05;            // side of the cubes (m)
    double angle = 25.0;            // degrees between the surfaces of two cubes that are never joined
    double colour = 0.0;            // colour step (0..1 of the largest RGB distance) never crossed; 0: colours unused
    double crease = 0.05;           // a cube whose points bend more than this (0..1/3 of their spread off a plane) is not crossed; 0: off
    double scale = 20.0;            // larger: larger pieces
    std::size_t min_points = 30;    // smaller pieces join a neighbour they may join (never over a bend or colour step)
    std::size_t neighbours = 12;    // cubes a surface direction is taken from
};

struct SegmentShape {
    double linear = 0, planar = 0, scatter = 0;  // of the spread of the points (they sum to 1)
};

// A segment number for each point: 0, 1, … in order of each segment's first point. `rgb`: 0xRRGGBB a point, or
// empty.
std::vector<std::int64_t> segments(Xyz xyz, std::span<const std::uint32_t> rgb, const SegmentSettings& settings = {});

// How the points spread: along a line (a streak, a cable, a pole), over a plane, or every way.
SegmentShape shape_of(Xyz xyz);

}  // namespace mapbarber::algo
