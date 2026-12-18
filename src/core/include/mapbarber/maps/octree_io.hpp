// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// OctoMap files (.bt binary, .ot full: OcTree, OcTreeStamped, ColorOcTree) read and written straight from their node
// stream, as the Python version's octree.py does: no tree of pointers is ever built. Cells come out as voxel keys
// (algo/voxels.hpp), the leaves of the file beside them, so that writing can put back what an editor of occupied
// cells does not show: free space, the individual occupancy values and the colours. The tests let liboctomap read
// what is written here.
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::maps {

inline constexpr int kTreeDepth = 16;
inline constexpr float kOccupiedLogOdds = 3.5f, kFreeLogOdds = -2.0f;
inline constexpr std::uint64_t kMaxExpandedCells = 150'000'000;

// Cell indices counted from the corner of the tree (key + 2^15), interleaved with x in the lowest bit.
std::uint64_t morton(std::int64_t key) noexcept;
std::int64_t key_of_morton(std::uint64_t code) noexcept;

// Leaves as the file has them, in Morton order. A binary octree only keeps its free ones: the rest is in the cells.
struct Leaves {
    memory::Buffer<std::uint64_t> bases;   // Morton code of the first cell
    memory::Buffer<std::uint8_t> levels;   // 0: one cell; each level up is twice as wide
    memory::Buffer<float> values;          // log-odds; above zero: occupied
    memory::Buffer<std::uint8_t> colours;  // three a leaf, or none at all
    std::string tree_id = "OcTree";
    std::size_t size() const noexcept { return bases.size(); }
    bool has_free() const noexcept;
    bool graded() const noexcept;          // the values say more than occupied or free
};

struct OctreeFile {
    memory::Buffer<std::int64_t> occupied;  // sorted keys of occupied cells
    double resolution = 0.05;
    std::string tree_id;
    std::uint64_t free_cells = 0;           // finest-level cells the file marks free
    Leaves leaves;
};

// Throws std::runtime_error for damaged files, unknown tree types or more than kMaxExpandedCells occupied cells.
OctreeFile read_octree(const std::filesystem::path& path);

// `keys` sorted. The free space of `leaves` is kept wherever no occupied cell sits; a full octree also keeps values
// and colours, new cells get the defaults. Files are replaced only when writing succeeded.
void write_bt(const std::filesystem::path& path, std::span<const std::int64_t> keys, double resolution, const Leaves* leaves = nullptr);
void write_ot(const std::filesystem::path& path, std::span<const std::int64_t> keys, double resolution, const Leaves* leaves = nullptr);

}  // namespace mapbarber::maps
