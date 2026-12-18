// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Point algorithms work on plain coordinate arrays: x y z of each point in turn, as doubles (the Python version
// works in float64 too). Results are point indices.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mapbarber::algo {

using Xyz = std::span<const double>;
using Indices = std::vector<std::int64_t>;

inline std::size_t count(Xyz xyz) noexcept { return xyz.size() / 3; }
std::vector<double> gather(Xyz xyz, std::span<const std::int64_t> ids);

}  // namespace mapbarber::algo
