// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Voxel keys (voxels.py / convert.py): cell indices packed into sortable int64, as liboctomap keys are.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "mapbarber/algo/points.hpp"

namespace mapbarber::algo {

inline constexpr std::int64_t kOffset = 1 << 15;

// Throws std::out_of_range outside ±32768 cells per axis.
std::int64_t pack(std::int64_t i, std::int64_t j, std::int64_t k);
std::array<std::int64_t, 3> unpack(std::int64_t key) noexcept;
std::array<double, 3> center(std::int64_t key, double resolution) noexcept;

// Sorted unique keys of the cells holding the (finite) points; points outside the key range are left out.
std::vector<std::int64_t> voxelize(Xyz xyz, double resolution);
// The key of each point's cell, one per point.
std::vector<std::int64_t> point_keys(Xyz xyz, double resolution);

struct GridCells {
    std::vector<std::uint8_t> cells;  // rows (y) of columns (x): kFree, kOccupied or kUnknown
    std::size_t width = 0, height = 0;
    double resolution = 0.05;
    std::array<double, 3> origin{};   // x, y, yaw of the lower-left corner
};
inline constexpr std::uint8_t kFree = 0, kOccupied = 1, kUnknown = 2;  // grid.py FREE, OCCUPIED, UNKNOWN

// Voxels of a height band projected onto the ground plane (convert.voxels_to_grid).
GridCells voxels_to_grid(const std::vector<std::int64_t>& keys, double resolution, double z_low, double z_high,
                         std::uint8_t empty = kUnknown, const std::vector<std::int64_t>& free_keys = {});
// Occupied cells extruded into walls (convert.grid_to_voxels).
std::vector<std::int64_t> grid_to_voxels(const GridCells& grid, double height);

}  // namespace mapbarber::algo
