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

// scipy.ndimage.median_filter(size=7, mode="nearest")
Grid median7(const Grid& in) {
    Grid out = in;
    std::vector<double> window(49);
    for (std::size_t r = 0; r < in.rows; ++r)
        for (std::size_t c = 0; c < in.columns; ++c) {
            std::size_t n = 0;
            for (int dr = -3; dr <= 3; ++dr)
                for (int dc = -3; dc <= 3; ++dc) {
                    const auto rr = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(r) + dr, 0, static_cast<std::ptrdiff_t>(in.rows) - 1));
                    const auto cc = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(c) + dc, 0, static_cast<std::ptrdiff_t>(in.columns) - 1));
                    window[n++] = in.at(rr, cc);
                }
            std::nth_element(window.begin(), window.begin() + 24, window.end());
            out.at(r, c) = window[24];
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
    std::vector<std::size_t> order(members.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {  // np.lexsort((z, flat))
        if (flat[a] != flat[b]) return flat[a] < flat[b];
        return xyz[3 * members[a] + 2] < xyz[3 * members[b] + 2];
    });
    Grid height{static_cast<std::size_t>(shape[0]), static_cast<std::size_t>(shape[1]),
                std::vector<double>(static_cast<std::size_t>(shape[0] * shape[1]), NAN)};
    std::vector<bool> known(height.value.size(), false);
    for (std::size_t start = 0; start < order.size();) {
        std::size_t end = start;
        while (end < order.size() && flat[order[end]] == flat[order[start]]) ++end;
        const std::size_t n = end - start;
        if (n >= least) {
            const std::size_t pick = order[start + static_cast<std::size_t>(std::floor(static_cast<double>(n) * low_share))];
            height.value[static_cast<std::size_t>(flat[order[start]])] = xyz[3 * members[pick] + 2];
            known[static_cast<std::size_t>(flat[order[start]])] = true;
        }
        start = end;
    }
    if (std::none_of(known.begin(), known.end(), [](bool k) { return k; })) return out;
    const double rise = std::tan(slope * kDegree) * cell;
    auto filled = [&]() {
        const auto nearest = nearest_known(known, height.rows, height.columns);
        Grid out_grid = height;
        for (std::size_t i = 0; i < nearest.size(); ++i) out_grid.value[i] = height.value[nearest[i]];
        return out_grid;
    };
    for (int round = 0; round < 3; ++round) {
        const Grid around = median7(filled());
        std::size_t pits = 0, known_count = 0;
        std::vector<bool> pit(known.size(), false);
        for (std::size_t i = 0; i < known.size(); ++i) {
            known_count += known[i];
            if (known[i] && height.value[i] < around.value[i] - (3 * rise + pit_depth)) pit[i] = true, ++pits;
        }
        if (pits == 0 || pits == known_count) break;
        for (std::size_t i = 0; i < known.size(); ++i)
            if (pit[i]) height.value[i] = NAN, known[i] = false;
    }
    Grid level = filled();
    const double diagonal = rise * std::sqrt(2.0);
    const std::size_t rounds = static_cast<std::size_t>(std::max(shape[0], shape[1])) + 2;
    for (std::size_t round = 0; round < rounds; ++round) {
        Grid lowest = level;
        for (std::size_t r = 0; r < level.rows; ++r)
            for (std::size_t c = 0; c < level.columns; ++c) {
                double best = level.at(r, c);
                for (int dx = -1; dx <= 1; ++dx)
                    for (int dy = -1; dy <= 1; ++dy) {
                        if (!dx && !dy) continue;
                        const auto rr = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(r) + dx, 0, static_cast<std::ptrdiff_t>(level.rows) - 1));
                        const auto cc = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(c) + dy, 0, static_cast<std::ptrdiff_t>(level.columns) - 1));
                        best = std::min(best, level.at(rr, cc) + (dx && dy ? diagonal : rise));
                    }
                lowest.at(r, c) = best;
            }
        if (lowest.value == level.value) break;
        level = std::move(lowest);
    }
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
        for (std::size_t p = 0; p < n; ++p) keep[p] = xyz[3 * p + 2] >= level_at(first, xyz[3 * p], xyz[3 * p + 1]) - margin;
    }
    Indices kept;
    for (std::size_t p = 0; p < n; ++p)
        if (keep[p]) kept.push_back(static_cast<std::int64_t>(p));
    const Surface fine = surface_of(xyz, kept, settings.cell, settings.slope, settings.low_share, 1, 2 * settings.tolerance);
    if (!fine.height) return out;
    const double below = -2 * settings.tolerance - std::tan(settings.slope * kDegree) * settings.cell;
    for (std::size_t p = 0; p < n; ++p) {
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

Indices smart_pick_object(Xyz xyz, std::size_t seed, const SmartSettings& settings) {
    const std::size_t n = count(xyz);
    Indices part(n), low;
    std::iota(part.begin(), part.end(), 0);
    if (settings.clearance > 0) {
        try {
            const auto height = height_above_ground(xyz, {settings.cell, settings.slope, settings.clearance, 0.05});
            std::vector<bool> flat(n);
            for (std::size_t p = 0; p < n; ++p) flat[p] = std::isfinite(height[p]) && height[p] <= settings.clearance;
            part.clear();
            for (std::size_t p = 0; p < n; ++p)
                if (flat[p] == flat[seed]) part.push_back(static_cast<std::int64_t>(p));
            if (!flat[seed])
                for (std::size_t p = 0; p < n; ++p)
                    if (flat[p] && height[p] > settings.clearance / 3.0) low.push_back(static_cast<std::int64_t>(p));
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
