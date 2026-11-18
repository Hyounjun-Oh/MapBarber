#include "mapbarber/algo/filters.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::algo {

Indices statistical_outliers(Xyz xyz, std::size_t neighbours, double ratio) {
    const std::size_t n = count(xyz);
    if (n <= neighbours) return {};
    const spatial::KdTree tree(xyz);
    std::vector<double> mean(n);
    std::vector<std::uint32_t> index(neighbours + 1);
    std::vector<double> distance(neighbours + 1);
    for (std::size_t p = 0; p < n; ++p) {
        tree.nearest(&xyz[3 * p], neighbours + 1, index.data(), distance.data());
        double sum = 0;  // in the order numpy adds: columns 1..k left to right
        for (std::size_t j = 1; j <= neighbours; ++j) sum += distance[j];
        mean[p] = sum / static_cast<double>(neighbours);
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
    Indices out;
    for (std::size_t p = 0; p < n; ++p)
        if (tree.count_within(&xyz[3 * p], radius) - 1 < minimum) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

Indices downsample_surplus(Xyz xyz, double leaf) {
    const std::size_t n = count(xyz);
    if (n == 0) return {};
    std::vector<std::array<std::int64_t, 3>> cells(n);
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) cells[p][a] = static_cast<std::int64_t>(std::floor(xyz[3 * p + a] / leaf));
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return cells[a] < cells[b]; });
    std::vector<bool> keep(n, false);
    for (std::size_t i = 0; i < n; ++i)
        if (i == 0 || cells[order[i]] != cells[order[i - 1]]) keep[order[i]] = true;  // the first point of each cell
    Indices out;
    for (std::size_t p = 0; p < n; ++p)
        if (!keep[p]) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

}  // namespace mapbarber::algo
