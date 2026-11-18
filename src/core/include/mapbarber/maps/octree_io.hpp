// OctoMap files (.bt binary, .ot full: OcTree, OcTreeStamped, ColorOcTree) through liboctomap, turned into the
// voxel keys the rest of MapBarber works with: one int64 per finest-level cell, packed like the Python version's
// voxels.pack (octomap key x << 32 | y << 16 | z), sorted.
//
// liboctomap builds a pointer tree while reading; it is freed as soon as the keys are out, so only the keys
// (8 bytes a cell) stay in memory.
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::maps {

struct OctreeFile {
    memory::Buffer<std::int64_t> occupied;  // sorted packed keys of occupied cells
    double resolution = 0.05;
    std::string tree_id;                    // "OcTree", "OcTreeStamped", "ColorOcTree"
    std::uint64_t free_cells = 0;           // finest-level cells the file marks free (kept, not expanded)
};

inline constexpr std::uint64_t kMaxExpandedCells = 150'000'000;

// Throws std::runtime_error for damaged files, unknown tree types or more than kMaxExpandedCells occupied cells.
OctreeFile read_octree(const std::filesystem::path& path);

// A binary octree of occupied cells; replaced only when writing succeeded.
void write_bt(const std::filesystem::path& path, std::span<const std::int64_t> keys, double resolution);

}  // namespace mapbarber::maps
