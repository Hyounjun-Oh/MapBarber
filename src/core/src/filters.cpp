// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/filters.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::algo {

Indices statistical_outliers(Xyz xyz, std::size_t neighbours, double ratio) {
    const std::size_t n = count(xyz);
    if (n <= neighbours) return {};
    const spatial::KdTree tree(xyz);
    std::vector<double> mean(n);
    const auto all = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel
    {
        std::vector<std::uint32_t> index(neighbours + 1);
        std::vector<double> distance(neighbours + 1);
#pragma omp for schedule(dynamic, 4096)
        for (std::ptrdiff_t k = 0; k < all; ++k) {
            const auto p = static_cast<std::size_t>(k);
            tree.nearest(&xyz[3 * p], neighbours + 1, index.data(), distance.data());
            double sum = 0;  // in the order numpy adds: columns 1..k left to right
            for (std::size_t j = 1; j <= neighbours; ++j) sum += distance[j];
            mean[p] = sum / static_cast<double>(neighbours);
        }
    }
    // numpy's mean and std use pairwise summation; plain long double sums agree to far below the threshold.
    long double total = 0;
    for (const double m : mean) total += m;
    const long double average = total / static_cast<long double>(n);
    long double spread = 0;
    for (const double m : mean) spread += (m - average) * (m - average);
    const double limit = static_cast<double>(average + static_cast<long double>(ratio) * std::sqrt(spread / static_cast<long double>(n)));
    Indices out;
    for (std::size_t p = 0; p < n; ++p)
        if (mean[p] > limit) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

Indices sparse_points(Xyz xyz, double radius, std::size_t minimum) {
    const std::size_t n = count(xyz);
    if (n == 0) return {};
    const spatial::KdTree tree(xyz);
    // Whether there are enough is known from the nearest few: where points are dense, counting all would take long.
    const std::size_t enough = minimum + 1;  // the point itself is among them
    std::vector<char> few(n);
    const auto all = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel
    {
        std::vector<std::uint32_t> index(enough);
        std::vector<double> distance(enough);
#pragma omp for schedule(dynamic, 4096)
        for (std::ptrdiff_t k = 0; k < all; ++k) {
            const double* at = &xyz[3 * static_cast<std::size_t>(k)];
            const std::size_t found = tree.nearest(at, enough, index.data(), distance.data(), radius * (1 + 1e-6));
            std::size_t within = 0;  // the boundary belongs to it
            for (std::size_t j = 0; j < found; ++j) {
                const double *other = &xyz[3 * std::size_t{index[j]}], x = other[0] - at[0], y = other[1] - at[1], z = other[2] - at[2];
                within += x * x + y * y + z * z <= radius * radius;
            }
            few[static_cast<std::size_t>(k)] = within < enough;
        }
    }
    Indices out;
    for (std::size_t p = 0; p < n; ++p)
        if (few[p]) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

Indices downsample_surplus(Xyz xyz, double leaf) {
    const std::size_t n = count(xyz);
    if (n == 0) return {};
    double low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (std::size_t p = 0; p < n; ++p)
        for (std::size_t a = 0; a < 3; ++a) {
            const double cell = std::floor(xyz[3 * p + a] / leaf);
            low[a] = std::min(low[a], cell), high[a] = std::max(high[a], cell);
        }
    if ((high[0] - low[0] + 1) * (high[1] - low[1] + 1) * (high[2] - low[2] + 1) >= 9e18) throw std::runtime_error("the points spread too far for this cell size; use larger cells");
    const auto columns = static_cast<std::uint64_t>(high[1] - low[1] + 1), layers = static_cast<std::uint64_t>(high[2] - low[2] + 1);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> cells(n);
    const auto all = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel for schedule(static)
    for (std::ptrdiff_t k = 0; k < all; ++k) {
        const auto p = static_cast<std::size_t>(k);
        const auto at = [&](std::size_t a) { return static_cast<std::uint64_t>(std::floor(xyz[3 * p + a] / leaf) - low[a]); };
        cells[p] = {(at(0) * columns + at(1)) * layers + at(2), static_cast<std::uint32_t>(p)};
    }
    std::sort(cells.begin(), cells.end());
    std::vector<bool> keep(n, false);
    for (std::size_t i = 0; i < n; ++i)
        if (i == 0 || cells[i].first != cells[i - 1].first) keep[cells[i].second] = true;  // the first point of each cell
    Indices out;
    for (std::size_t p = 0; p < n; ++p)
        if (!keep[p]) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

}  // namespace mapbarber::algo
