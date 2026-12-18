// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/voxels.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mapbarber::algo {

std::vector<double> gather(Xyz xyz, std::span<const std::int64_t> ids) {
    std::vector<double> out(ids.size() * 3);
    for (std::size_t i = 0; i < ids.size(); ++i)
        for (int a = 0; a < 3; ++a) out[3 * i + a] = xyz[3 * static_cast<std::size_t>(ids[i]) + a];
    return out;
}

std::int64_t pack(std::int64_t i, std::int64_t j, std::int64_t k) {
    i += kOffset, j += kOffset, k += kOffset;
    if (i < 0 || j < 0 || k < 0 || i > 0xFFFF || j > 0xFFFF || k > 0xFFFF)
        throw std::out_of_range("cell index outside the supported range of ±32768 cells per axis; use a larger voxel size");
    return (i << 32) | (j << 16) | k;
}

std::array<std::int64_t, 3> unpack(std::int64_t key) noexcept {
    return {((key >> 32) & 0xFFFF) - kOffset, ((key >> 16) & 0xFFFF) - kOffset, (key & 0xFFFF) - kOffset};
}

std::array<double, 3> center(std::int64_t key, double resolution) noexcept {
    const auto c = unpack(key);
    return {(static_cast<double>(c[0]) + 0.5) * resolution, (static_cast<double>(c[1]) + 0.5) * resolution,
            (static_cast<double>(c[2]) + 0.5) * resolution};
}

namespace {
std::int64_t cell_of(double value, double resolution) { return static_cast<std::int64_t>(std::floor(value / resolution + 1e-9)); }
}  // namespace

std::vector<std::int64_t> voxelize(Xyz xyz, double resolution) {
    if (!(resolution > 0)) throw std::invalid_argument("the voxel size must be greater than zero");
    std::vector<std::int64_t> keys;
    keys.reserve(count(xyz));
    for (std::size_t p = 0; p < count(xyz); ++p) {
        const double* v = &xyz[3 * p];
        if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
        std::int64_t c[3];
        bool inside = true;
        for (int a = 0; a < 3; ++a) {
            c[a] = cell_of(v[a], resolution);
            inside = inside && c[a] >= -kOffset && c[a] < kOffset;
        }
        if (inside) keys.push_back(pack(c[0], c[1], c[2]));
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    return keys;
}

std::vector<std::int64_t> point_keys(Xyz xyz, double resolution) {
    std::vector<std::int64_t> keys(count(xyz));
    for (std::size_t p = 0; p < keys.size(); ++p)
        keys[p] = pack(cell_of(xyz[3 * p], resolution), cell_of(xyz[3 * p + 1], resolution), cell_of(xyz[3 * p + 2], resolution));
    return keys;
}

GridCells voxels_to_grid(const std::vector<std::int64_t>& keys, double resolution, double z_low, double z_high,
                         std::uint8_t empty, const std::vector<std::int64_t>& free_keys) {
    std::vector<std::array<std::int64_t, 2>> cells, ground;
    for (const auto key : keys) {
        const auto c = unpack(key);
        const double z = (static_cast<double>(c[2]) + 0.5) * resolution;
        if (z >= z_low && z <= z_high) cells.push_back({c[0], c[1]});
    }
    for (const auto key : free_keys) {
        const auto c = unpack(key);
        ground.push_back({c[0], c[1]});
    }
    if (cells.empty() && ground.empty()) throw std::runtime_error("no voxels inside the height band");
    std::int64_t low[2] = {INT64_MAX, INT64_MAX}, high[2] = {INT64_MIN, INT64_MIN};
    for (const auto* list : {&cells, &ground})
        for (const auto& c : *list)
            for (int a = 0; a < 2; ++a) low[a] = std::min(low[a], c[a]), high[a] = std::max(high[a], c[a]);
    GridCells grid;
    grid.width = static_cast<std::size_t>(high[0] - low[0] + 1);
    grid.height = static_cast<std::size_t>(high[1] - low[1] + 1);
    grid.resolution = resolution;
    grid.origin = {static_cast<double>(low[0]) * resolution, static_cast<double>(low[1]) * resolution, 0.0};
    grid.cells.assign(grid.width * grid.height, empty);
    auto at = [&](const std::array<std::int64_t, 2>& c) -> std::uint8_t& {
        return grid.cells[static_cast<std::size_t>(c[1] - low[1]) * grid.width + static_cast<std::size_t>(c[0] - low[0])];
    };
    for (const auto& c : ground) at(c) = kFree;
    for (const auto& c : cells) at(c) = kOccupied;
    return grid;
}

std::vector<std::int64_t> grid_to_voxels(const GridCells& grid, double height) {
    if (!(height > 0)) throw std::invalid_argument("the wall height must be greater than zero");
    constexpr int kSamples = 4;
    const double yaw = grid.origin[2];
    const bool turned = std::fmod(yaw, 3.14159265358979323846 / 2) != 0.0;
    const double c = std::cos(yaw), s = std::sin(yaw);
    std::vector<std::array<std::int64_t, 2>> base;
    for (std::size_t row = 0; row < grid.height; ++row)
        for (std::size_t column = 0; column < grid.width; ++column) {
            if (grid.cells[row * grid.width + column] != kOccupied) continue;
            const int samples = turned ? kSamples : 1;
            for (int a = 0; a < samples; ++a)
                for (int b = 0; b < samples; ++b) {
                    const double r = static_cast<double>(row) + (turned ? (a + 0.5) / kSamples - 0.5 : 0.0);
                    const double q = static_cast<double>(column) + (turned ? (b + 0.5) / kSamples - 0.5 : 0.0);
                    const double x = (q + 0.5) * grid.resolution, y = (r + 0.5) * grid.resolution;
                    const double wx = grid.origin[0] + c * x - s * y, wy = grid.origin[1] + s * x + c * y;
                    base.push_back({static_cast<std::int64_t>(std::floor(wx / grid.resolution + 1e-9)),
                                    static_cast<std::int64_t>(std::floor(wy / grid.resolution + 1e-9))});
                }
        }
    std::sort(base.begin(), base.end());
    base.erase(std::unique(base.begin(), base.end()), base.end());
    const int layers = std::max(static_cast<int>(std::nearbyint(height / grid.resolution)), 1);  // Python round(): ties to even
    std::vector<std::int64_t> keys;
    keys.reserve(base.size() * static_cast<std::size_t>(layers));
    for (int layer = 0; layer < layers; ++layer)
        for (const auto& b : base) keys.push_back(pack(b[0], b[1], layer));
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    return keys;
}

}  // namespace mapbarber::algo
