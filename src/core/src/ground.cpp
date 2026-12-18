// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/ground.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace mapbarber::algo {

namespace {

constexpr double kDegree = 3.14159265358979323846 / 180.0;

struct Grid {
    std::size_t rows = 0, columns = 0;  // rows along x, columns along y (as the Python arrays)
    std::vector<double> value;
    double& at(std::size_t r, std::size_t c) { return value[r * columns + c]; }
    double at(std::size_t r, std::size_t c) const { return value[r * columns + c]; }
};

// For every cell, the index of the nearest known cell (exact Euclidean feature transform, two passes of lower
// envelopes): scipy.ndimage.distance_transform_edt(~known, return_indices=True).
std::vector<std::size_t> nearest_known(const std::vector<bool>& known, std::size_t rows, std::size_t columns) {
    const double far = std::numeric_limits<double>::infinity();
    // pass 1: along each column (over rows), nearest known row
    std::vector<double> d1(rows * columns, far);
    std::vector<std::size_t> r1(rows * columns, 0);
    for (std::size_t c = 0; c < columns; ++c) {
        std::ptrdiff_t last = -1;
        for (std::size_t r = 0; r < rows; ++r) {
            if (known[r * columns + c]) last = static_cast<std::ptrdiff_t>(r);
            if (last >= 0) d1[r * columns + c] = static_cast<double>(r - static_cast<std::size_t>(last)), r1[r * columns + c] = static_cast<std::size_t>(last);
        }
        last = -1;
        for (std::size_t r = rows; r-- > 0;) {
            if (known[r * columns + c]) last = static_cast<std::ptrdiff_t>(r);
            if (last >= 0 && static_cast<double>(static_cast<std::size_t>(last) - r) < d1[r * columns + c])
                d1[r * columns + c] = static_cast<double>(static_cast<std::size_t>(last) - r), r1[r * columns + c] = static_cast<std::size_t>(last);
        }
    }
    // pass 2: along each row (over columns), lower envelope of parabolas c' -> d1(r, c')^2 + (c - c')^2
    std::vector<std::size_t> out(rows * columns, 0);
    std::vector<std::size_t> v(columns);
    std::vector<double> z(columns + 1);
    for (std::size_t r = 0; r < rows; ++r) {
        auto f = [&](std::size_t c) { const double d = d1[r * columns + c]; return d * d; };
        std::ptrdiff_t k = -1;
        for (std::size_t q = 0; q < columns; ++q) {
            if (!std::isfinite(f(q))) continue;
            if (k < 0) {
                k = 0, v[0] = q, z[0] = -far, z[1] = far;
                continue;
            }
            double s;
            while (true) {
                const std::size_t p = v[static_cast<std::size_t>(k)];
                s = ((f(q) + static_cast<double>(q * q)) - (f(p) + static_cast<double>(p * p))) / (2.0 * (static_cast<double>(q) - static_cast<double>(p)));
                if (s <= z[static_cast<std::size_t>(k)] && k > 0) --k;
                else break;
            }
            if (s <= z[static_cast<std::size_t>(k)]) {  // k == 0 and q dominates
                v[0] = q, z[0] = -far, z[1] = far;
                continue;
            }
            ++k;
            v[static_cast<std::size_t>(k)] = q, z[static_cast<std::size_t>(k)] = s, z[static_cast<std::size_t>(k) + 1] = far;
        }
        if (k < 0) continue;
        std::size_t j = 0;
        for (std::size_t c = 0; c < columns; ++c) {
            while (z[j + 1] < static_cast<double>(c)) ++j;
            const std::size_t best = v[j];
            out[r * columns + c] = r1[r * columns + best] * columns + best;
        }
    }
    return out;
}

// Known cells far below the cells around them: height < median of the 7 x 7 cells (scipy's median_filter, edges
// repeated) - `depth`. The median itself is not needed: it lies that far above exactly when at least 25 of the 49
// cells do.
std::vector<bool> pits_of(const Grid& filled, const std::vector<bool>& known, double depth) {
    const std::size_t wide = filled.columns + 6;
    std::vector<double> padded((filled.rows + 6) * wide);
    for (std::size_t r = 0; r < filled.rows + 6; ++r) {
        const std::size_t from = std::min(r < 3 ? 0 : r - 3, filled.rows - 1);
        for (std::size_t c = 0; c < wide; ++c) padded[r * wide + c] = filled.at(from, std::min(c < 3 ? 0 : c - 3, filled.columns - 1));
    }
    std::vector<bool> out(known.size(), false);
    for (std::size_t r = 0; r < filled.rows; ++r)
        for (std::size_t c = 0; c < filled.columns; ++c) {
            if (!known[r * filled.columns + c]) continue;
            const double height = filled.at(r, c);
            int above = 0;
            for (std::size_t dr = 0; dr < 7; ++dr) {
                const double* row = &padded[(r + dr) * wide + c];
                for (std::size_t dc = 0; dc < 7; ++dc) above += height < row[dc] - depth;
            }
            out[r * filled.columns + c] = above >= 25;
        }
    return out;
}

struct Surface {
    double low[2] = {0, 0};
    double cell = 0.5;
    std::optional<Grid> height;
};

Surface surface_of(Xyz xyz, std::span<const std::int64_t> members, double cell, double slope, double low_share, std::size_t least,
                   double pit_depth) {
    Surface out;
    out.cell = cell;
    out.low[0] = out.low[1] = INFINITY;
    for (const auto p : members) out.low[0] = std::min(out.low[0], xyz[3 * p]), out.low[1] = std::min(out.low[1], xyz[3 * p + 1]);
    std::int64_t shape[2] = {0, 0};
    std::vector<std::int64_t> flat(members.size());
    for (std::size_t i = 0; i < members.size(); ++i) {
        const auto p = static_cast<std::size_t>(members[i]);
        const auto ix = static_cast<std::int64_t>(std::floor((xyz[3 * p] - out.low[0]) / cell));
        const auto iy = static_cast<std::int64_t>(std::floor((xyz[3 * p + 1] - out.low[1]) / cell));
        shape[0] = std::max(shape[0], ix + 1), shape[1] = std::max(shape[1], iy + 1);
        flat[i] = ix;  // finished below once the shape is known
        flat[i] = ix * (1LL << 32) + iy;
    }
    if (shape[0] * shape[1] > 60'000'000) throw std::runtime_error("the cloud spreads too far for this cell size; use larger cells");
    for (auto& f : flat) f = (f >> 32) * shape[1] + (f & 0xFFFFFFFF);
    Grid height{static_cast<std::size_t>(shape[0]), static_cast<std::size_t>(shape[1]),
                std::vector<double>(static_cast<std::size_t>(shape[0] * shape[1]), NAN)};
    std::vector<bool> known(height.value.size(), false);
    // The heights of each cell side by side; of each, only the one at the low share is wanted, so nothing is sorted.
    std::vector<std::uint32_t> from(height.value.size() + 1, 0);
    for (const auto f : flat) ++from[static_cast<std::size_t>(f) + 1];
    for (std::size_t c = 1; c < from.size(); ++c) from[c] += from[c - 1];
    std::vector<double> z(members.size());
    {
        std::vector<std::uint32_t> next(from.begin(), from.end() - 1);
        for (std::size_t i = 0; i < members.size(); ++i) z[next[static_cast<std::size_t>(flat[i])]++] = xyz[3 * members[i] + 2];
    }
    const auto cells = static_cast<std::ptrdiff_t>(height.value.size());
#pragma omp parallel for schedule(dynamic, 1024)
    for (std::ptrdiff_t c = 0; c < cells; ++c) {
        const auto k = static_cast<std::size_t>(c);
        const std::size_t n = from[k + 1] - from[k];
        if (!n || n < least) continue;
        const auto first = z.begin() + from[k], wanted = first + static_cast<std::ptrdiff_t>(std::floor(static_cast<double>(n) * low_share));
        std::nth_element(first, wanted, z.begin() + from[k + 1]);
        height.value[k] = *wanted;
    }
    for (std::size_t k = 0; k < height.value.size(); ++k) known[k] = from[k + 1] > from[k] && from[k + 1] - from[k] >= least;
    if (std::none_of(known.begin(), known.end(), [](bool k) { return k; })) return out;
    const double rise = std::tan(slope * kDegree) * cell;
    auto filled = [&]() {
        const auto nearest = nearest_known(known, height.rows, height.columns);
        Grid out_grid = height;
        for (std::size_t i = 0; i < nearest.size(); ++i) out_grid.value[i] = height.value[nearest[i]];
        return out_grid;
    };
    for (int round = 0; round < 3; ++round) {
        const auto pit = pits_of(filled(), known, 3 * rise + pit_depth);
        const auto pits = std::count(pit.begin(), pit.end(), true);
        if (pits == 0 || pits == std::count(known.begin(), known.end(), true)) break;
        for (std::size_t i = 0; i < known.size(); ++i)
            if (pit[i]) height.value[i] = NAN, known[i] = false;
    }
    Grid level = filled();
    // No cell may stand higher than a neighbour plus the rise: every round lowers all cells at once from the round
    // before, until nothing changes. A rim of infinity stands for "no neighbour" (the repeated edge Python pads with
    // never lowers a cell), and only rows beside one that changed can change again.
    const double diagonal = rise * std::sqrt(2.0);
    const std::size_t rows = level.rows, columns = level.columns, wide = columns + 2;
    const std::size_t rounds = std::max(rows, columns) + 2;
    std::vector<double> before((rows + 2) * wide, INFINITY);
    for (std::size_t r = 0; r < rows; ++r)
        std::copy_n(&level.value[r * columns], columns, &before[(r + 1) * wide + 1]);
    std::vector<double> after = before;
    std::vector<char> changed(rows + 2, 0), next(rows + 2, 0);
    std::fill_n(changed.begin() + 1, rows, 1);
    for (std::size_t round = 0; round < rounds; ++round) {
        bool any = false;
        for (std::size_t r = 1; r <= rows; ++r) {
            const double *mid = &before[r * wide], *up = mid - wide, *down = mid + wide;
            double* to = &after[r * wide];
            next[r] = 0;
            if (!changed[r - 1] && !changed[r] && !changed[r + 1]) {
                std::copy_n(mid, wide, to);
                continue;
            }
            bool lower = false;
            for (std::size_t c = 1; c <= columns; ++c) {
                const double straight = std::min(std::min(up[c], down[c]), std::min(mid[c - 1], mid[c + 1])) + rise;
                const double across = std::min(std::min(up[c - 1], up[c + 1]), std::min(down[c - 1], down[c + 1])) + diagonal;
                const double best = std::min(mid[c], std::min(straight, across));
                lower |= best < mid[c];
                to[c] = best;
            }
            next[r] = lower, any |= lower;
        }
        if (!any) break;
        before.swap(after);
        changed.swap(next);
    }
    for (std::size_t r = 0; r < rows; ++r) std::copy_n(&before[(r + 1) * wide + 1], columns, &level.value[r * columns]);
    out.height = std::move(level);
    return out;
}

double level_at(const Surface& surface, double x, double y) {  // labels._level: bilinear between cell centres
    const Grid& g = *surface.height;
    const double px = (x - surface.low[0]) / surface.cell - 0.5, py = (y - surface.low[1]) / surface.cell - 0.5;
    const auto bx = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(px)), 0, static_cast<std::int64_t>(g.rows) - 1);
    const auto by = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(py)), 0, static_cast<std::int64_t>(g.columns) - 1);
    const auto ux = std::min<std::int64_t>(bx + 1, static_cast<std::int64_t>(g.rows) - 1);
    const auto uy = std::min<std::int64_t>(by + 1, static_cast<std::int64_t>(g.columns) - 1);
    const double fx = std::clamp(px - static_cast<double>(bx), 0.0, 1.0), fy = std::clamp(py - static_cast<double>(by), 0.0, 1.0);
    const auto at = [&](std::int64_t r, std::int64_t c) { return g.at(static_cast<std::size_t>(r), static_cast<std::size_t>(c)); };
    const double top = at(bx, by) * (1 - fy) + at(bx, uy) * fy;
    const double bottom = at(ux, by) * (1 - fy) + at(ux, uy) * fy;
    return top * (1 - fx) + bottom * fx;
}

}  // namespace

std::vector<double> height_above_ground(Xyz xyz, const GroundSettings& settings) {
    const std::size_t n = count(xyz);
    std::vector<double> out(n, NAN);
    if (n < 3) return out;
    Indices all(n);
    std::iota(all.begin(), all.end(), 0);
    const double coarse = std::max(4.0 * settings.cell, 2.0);
    const Surface first = surface_of(xyz, all, coarse, settings.slope, 0.1, 8, 0.3);
    std::vector<bool> keep(n, true);
    if (first.height) {
        const double margin = 2 * settings.tolerance + std::tan(settings.slope * kDegree) * coarse;
        const auto all_points = static_cast<std::ptrdiff_t>(n);
        std::vector<char> above(n);
#pragma omp parallel for schedule(static)
        for (std::ptrdiff_t k = 0; k < all_points; ++k) {
            const auto p = static_cast<std::size_t>(k);
            above[p] = xyz[3 * p + 2] >= level_at(first, xyz[3 * p], xyz[3 * p + 1]) - margin;
        }
        for (std::size_t p = 0; p < n; ++p) keep[p] = above[p] != 0;
    }
    Indices kept;
    for (std::size_t p = 0; p < n; ++p)
        if (keep[p]) kept.push_back(static_cast<std::int64_t>(p));
    const Surface fine = surface_of(xyz, kept, settings.cell, settings.slope, settings.low_share, 1, 2 * settings.tolerance);
    if (!fine.height) return out;
    const double below = -2 * settings.tolerance - std::tan(settings.slope * kDegree) * settings.cell;
    const auto every = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel for schedule(static)
    for (std::ptrdiff_t k = 0; k < every; ++k) {
        const auto p = static_cast<std::size_t>(k);
        if (!keep[p]) continue;
        const double offset = xyz[3 * p + 2] - level_at(fine, xyz[3 * p], xyz[3 * p + 1]);
        if (offset >= below) out[p] = offset;
    }
    return out;
}

std::vector<bool> ground(Xyz xyz, const GroundSettings& settings) {
    const auto height = height_above_ground(xyz, settings);
    std::vector<bool> out(height.size());
    for (std::size_t p = 0; p < height.size(); ++p) out[p] = std::isfinite(height[p]) && height[p] <= settings.tolerance;
    return out;
}

Indices smart_pick_object(Xyz xyz, std::size_t seed, const SmartSettings& settings, const std::vector<bool>& usable,
                          std::span<const std::size_t> groups) {
    const std::size_t n = count(xyz);
    const auto may = [&](std::size_t p) { return usable.empty() || usable[p]; };
    Indices part, low;
    for (std::size_t p = 0; p < n; ++p)
        if (may(p)) part.push_back(static_cast<std::int64_t>(p));
    if (settings.clearance > 0) {
        try {
            std::vector<double> height;
            for (std::size_t from = 0; from < n;) {
                std::size_t to = groups.empty() ? n : from;
                while (to < n && groups[to] == groups[from]) ++to;
                const auto some = height_above_ground(xyz.subspan(3 * from, 3 * (to - from)), {settings.cell, settings.slope, settings.clearance, 0.05});
                height.insert(height.end(), some.begin(), some.end());
                from = to;
            }
            std::vector<bool> flat(n);
            for (std::size_t p = 0; p < n; ++p) flat[p] = std::isfinite(height[p]) && height[p] <= settings.clearance;
            part.clear();
            for (std::size_t p = 0; p < n; ++p)
                if (flat[p] == flat[seed] && may(p)) part.push_back(static_cast<std::int64_t>(p));
            if (!flat[seed])
                for (std::size_t p = 0; p < n; ++p)
                    if (flat[p] && may(p) && height[p] > settings.clearance / 3.0) low.push_back(static_cast<std::int64_t>(p));
        } catch (const std::runtime_error&) {
            // a cloud too wide for the ground grid: pick without it, as the Python version does
        }
    }
    const auto local = gather(xyz, part);
    const auto at = static_cast<std::size_t>(std::lower_bound(part.begin(), part.end(), static_cast<std::int64_t>(seed)) - part.begin());
    Indices found;
    for (const auto i : connected(local, at, settings.gap, settings.bend, settings.reach / 3.0))
        found.push_back(part[static_cast<std::size_t>(i)]);
    return with_feet(xyz, std::move(found), std::move(low), settings.gap);
}

}  // namespace mapbarber::algo
