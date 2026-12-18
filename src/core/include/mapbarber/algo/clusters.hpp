// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Grouping points: connected groups, votes, planes, surface normals, and the connected-object pick
// (labels.py of the Python version).
#pragma once

#include <array>
#include <optional>

#include "mapbarber/algo/points.hpp"

namespace mapbarber::algo {

// Group number per integer cell (3 per cell): cells touching by a face, edge or corner belong together. Groups are
// numbered by the first of their cells in key order (as scipy's connected_components numbers them).
std::vector<std::int64_t> cell_components(std::span<const std::int64_t> cells);
// Group number per point: points belong together when a chain of steps of about `gap` joins them.
std::vector<std::int64_t> components(Xyz xyz, double gap);
Indices cluster_at(Xyz xyz, std::size_t seed, double gap);
Indices small_groups(Xyz xyz, double gap, std::size_t largest);

struct Vote {
    std::vector<std::int64_t> groups;  // sorted unique
    std::vector<std::uint16_t> winner;
    std::vector<double> purity;
};
// Majority class per group; unlabeled points do not vote, ties go by `priority` then the lower number, a class in
// `dominant` wins a group with a single point.
Vote vote(std::span<const std::int64_t> groups, std::span<const std::uint16_t> cls, std::span<const std::uint16_t> priority = {},
          std::span<const std::uint16_t> dominant = {});

// The flat patch around points[seed] (labels.plane_at).
Indices plane_at(Xyz xyz, std::size_t seed, double radius, double tolerance);

struct Normals {
    std::vector<std::array<double, 3>> normal;  // unit, arbitrary sign
    std::vector<double> bend;                   // 0 flat .. 1/3
};
// From the `neighbours` nearest of every point; `index` (k a point, self first) when already known.
Normals normals(Xyz xyz, std::size_t neighbours = 12, const std::vector<std::uint32_t>* index = nullptr, std::size_t k = 0);

// The smooth surface around points[seed]: steps up to `step` between points whose normals differ by at most `angle`
// degrees, never over a crease (labels.grow).
Indices grow(Xyz xyz, std::size_t seed, double step, double angle, double crease = 0.03);

// Points joined to points[seed] by steps of about `gap`, stopped at sharp bends of wide surfaces (labels.connected).
// With `cells` (three a point, for voxels) touching cells are joined instead of points within `gap`.
Indices connected(Xyz xyz, std::size_t seed, double gap, std::optional<double> bend = std::nullopt, double surface = 1.5,
                  std::size_t neighbours = 12, std::span<const std::int64_t> cells = {});
// `picked` plus the candidates that hang on to it by steps shorter than `reach` (labels.with_feet).
Indices with_feet(Xyz xyz, Indices picked, Indices candidates, double reach);

struct OrientedBox {
    std::array<double, 3> center, size;
    double yaw;
};
OrientedBox oriented_box(Xyz xyz);

}  // namespace mapbarber::algo
