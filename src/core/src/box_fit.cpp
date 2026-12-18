// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/box_fit.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::algo {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadian = 0.017453292519943295;  // np.radians multiplies by this
constexpr double kTailShare = 0.02, kGroupShare = 0.02, kOutsideShare = 0.05;
constexpr std::size_t kFew = 3, kTailLeast = 20;

// np.percentile(values, q) with numpy's default linear method, including its two-sided lerp.
// Selection instead of a full sort, as numpy does (np.partition).
double percentile(std::vector<double>& values, double q) {
    const double index = static_cast<double>(values.size() - 1) * (q / 100.0);
    const auto below = static_cast<std::size_t>(std::floor(index));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(below), values.end());
    const double a = values[below];
    const double b = below + 1 < values.size() ? *std::min_element(values.begin() + static_cast<std::ptrdiff_t>(below) + 1, values.end()) : a;
    const double t = index - static_cast<double>(below), diff = b - a;
    return t >= 0.5 ? b - diff * (1 - t) : a + diff * t;
}

// FittedBox from a centre, size and yaw, length along the longer side and yaw in [-pi, pi) (boxes._upright).
FittedBox upright(std::array<double, 3> centre, std::array<double, 3> size, double yaw, std::size_t count) {
    if (size[1] > size[0]) {
        std::swap(size[0], size[1]);
        yaw += kPi / 2;
    }
    yaw = std::fmod(yaw + kPi, 2 * kPi);
    if (yaw < 0) yaw += 2 * kPi;
    yaw -= kPi;
    FittedBox out;
    out.center = centre;
    for (int a = 0; a < 3; ++a) out.size[a] = std::max(size[a], 1e-3);
    out.yaw = yaw;
    out.points = count;
    return out;
}

bool inside(const FittedBox& box, const double* p, double grow) {
    const double ox = p[0] - box.center[0], oy = p[1] - box.center[1], oz = p[2] - box.center[2];
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    const double along = c * ox + s * oy, across = -s * ox + c * oy;
    return std::abs(along) <= (box.size[0] + grow) / 2 + 1e-9 && std::abs(across) <= (box.size[1] + grow) / 2 + 1e-9 &&
           std::abs(oz) <= (box.size[2] + grow) / 2 + 1e-9;
}

}  // namespace

double heading(std::span<const double> flat_in) {
    const std::size_t n = flat_in.size() / 2;
    if (n < 3) return 0.0;
    const std::size_t stride = std::max<std::size_t>(1, n / 1500);
    std::vector<double> x, y;
    for (std::size_t p = 0; p < n; p += stride) x.push_back(flat_in[2 * p]), y.push_back(flat_in[2 * p + 1]);
    auto best = [&](const std::vector<double>& degrees) {
        double best_mean = INFINITY, best_degree = 0;
        std::vector<double> u(x.size()), v(x.size()), work;
        for (const double degree : degrees) {
            const double angle = degree * kRadian, c = std::cos(angle), s = std::sin(angle);
            for (std::size_t i = 0; i < x.size(); ++i) u[i] = c * x[i] + s * y[i], v[i] = -s * x[i] + c * y[i];
            work = u;
            const double ul = percentile(work, 1), uh = percentile(work, 99);
            work = v;
            const double vl = percentile(work, 1), vh = percentile(work, 99);
            double sum = 0;
            for (std::size_t i = 0; i < x.size(); ++i)
                sum += std::min(std::min(std::abs(u[i] - ul), std::abs(uh - u[i])), std::min(std::abs(v[i] - vl), std::abs(vh - v[i])));
            const double mean = sum / static_cast<double>(x.size());
            if (mean < best_mean) best_mean = mean, best_degree = degree;
        }
        return best_degree;
    };
    std::vector<double> coarse;
    for (int i = 0; i < 30; ++i) coarse.push_back(3.0 * i);
    const double rough = best(coarse);
    std::vector<double> fine;
    for (int i = 0; i < 11; ++i) fine.push_back(rough + (-2.5 + 0.5 * i));
    double degree = std::fmod(best(fine), 90.0);
    if (degree < 0) degree += 90.0;
    return degree * kRadian;
}

double spacing(Xyz xyz) {
    const std::size_t n = count(xyz);
    const spatial::KdTree tree(xyz);
    std::vector<double> gaps;
    std::uint32_t index[2];
    double distance[2];
    for (std::size_t p = 0; p < n; p += std::max<std::size_t>(1, n / 2000)) {
        tree.nearest(&xyz[3 * p], 2, index, distance);
        gaps.push_back(distance[1]);
    }
    std::sort(gaps.begin(), gaps.end());
    const std::size_t m = gaps.size();
    return m % 2 ? gaps[m / 2] : (gaps[m / 2 - 1] + gaps[m / 2]) / 2.0;
}

std::vector<bool> body(Xyz xyz, double gap) {
    const std::size_t n = count(xyz);
    std::vector<bool> keep(n, true);
    if (n < 8) return keep;
    const auto group = components(xyz, std::max(gap, 3.0 * spacing(xyz)));
    std::vector<std::size_t> sizes(static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1, 0);
    for (const auto g : group) ++sizes[static_cast<std::size_t>(g)];
    double budget = std::max(kOutsideShare * static_cast<double>(n), static_cast<double>(kFew));
    std::vector<std::size_t> order(sizes.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return sizes[a] < sizes[b]; });
    const std::size_t biggest = *std::max_element(sizes.begin(), sizes.end());
    for (const auto number : order) {
        const double size = static_cast<double>(sizes[number]);
        if (size > std::max(kGroupShare * static_cast<double>(n), static_cast<double>(kFew)) || size > budget || sizes[number] == biggest) break;
        budget -= size;
        for (std::size_t p = 0; p < n; ++p)
            if (group[p] == static_cast<std::int64_t>(number)) keep[p] = false;
    }
    for (int round = 0; round < 2; ++round) {
        std::vector<double> flat;
        for (std::size_t p = 0; p < n; ++p)
            if (keep[p]) flat.push_back(xyz[3 * p]), flat.push_back(xyz[3 * p + 1]);
        const double yaw = heading(flat);
        const double c = std::cos(yaw), s = std::sin(yaw);
        std::vector<std::array<double, 3>> local(n);
        for (std::size_t p = 0; p < n; ++p)
            local[p] = {c * xyz[3 * p] + s * xyz[3 * p + 1], -s * xyz[3 * p] + c * xyz[3 * p + 1], xyz[3 * p + 2]};
        std::vector<std::size_t> members;
        for (std::size_t p = 0; p < n; ++p)
            if (keep[p]) members.push_back(p);
        const std::size_t allowed = std::max(kFew, static_cast<std::size_t>(kTailShare * static_cast<double>(members.size())));
        if (members.size() < kTailLeast) break;
        std::vector<bool> cut(n, false);
        for (int axis = 0; axis < 3; ++axis) {
            std::vector<std::size_t> order_axis = members;
            std::stable_sort(order_axis.begin(), order_axis.end(), [&](std::size_t a, std::size_t b) { return local[a][axis] < local[b][axis]; });
            std::vector<double> jumps(order_axis.size() - 1);
            for (std::size_t i = 0; i + 1 < order_axis.size(); ++i) jumps[i] = local[order_axis[i + 1]][axis] - local[order_axis[i]][axis];
            double inner = -INFINITY;
            for (std::size_t i = allowed; i + allowed < jumps.size(); ++i) inner = std::max(inner, jumps[i]);
            const double limit = std::max(gap / 2.0, 3.0 * inner);
            std::ptrdiff_t low = -1;
            for (std::size_t i = 0; i < allowed && i < jumps.size(); ++i)
                if (jumps[i] > limit) low = static_cast<std::ptrdiff_t>(i);
            std::ptrdiff_t high = -1;
            for (std::size_t i = 0; i < allowed && jumps.size() >= allowed; ++i)
                if (jumps[jumps.size() - allowed + i] > limit) { high = static_cast<std::ptrdiff_t>(i); break; }
            if (low >= 0)
                for (std::ptrdiff_t i = 0; i <= low; ++i) cut[order_axis[static_cast<std::size_t>(i)]] = true;
            if (high >= 0)
                for (std::size_t i = order_axis.size() - allowed + static_cast<std::size_t>(high); i < order_axis.size(); ++i) cut[order_axis[i]] = true;
        }
        std::size_t cut_kept = 0;
        bool any_cut = false;
        for (std::size_t p = 0; p < n; ++p) any_cut = any_cut || cut[p], cut_kept += cut[p] && keep[p];
        if (!any_cut || static_cast<double>(cut_kept) > budget) break;
        budget -= static_cast<double>(cut_kept);
        for (std::size_t p = 0; p < n; ++p)
            if (cut[p]) keep[p] = false;
    }
    return keep;
}

FittedBox fit(Xyz xyz, std::optional<double> gap) {
    const std::size_t n = count(xyz);
    if (gap && n >= 8) {
        const auto used = body(xyz, *gap);
        std::vector<double> flat;
        std::vector<std::size_t> inner;
        for (std::size_t p = 0; p < n; ++p)
            if (used[p]) inner.push_back(p), flat.push_back(xyz[3 * p]), flat.push_back(xyz[3 * p + 1]);
        const double yaw = heading(flat);
        const double c = std::cos(yaw), s = std::sin(yaw);
        double low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
        for (const auto p : inner) {
            const double t[3] = {c * xyz[3 * p] + s * xyz[3 * p + 1], -s * xyz[3 * p] + c * xyz[3 * p + 1], xyz[3 * p + 2]};
            for (int a = 0; a < 3; ++a) low[a] = std::min(low[a], t[a]), high[a] = std::max(high[a], t[a]);
        }
        const double m[3] = {(low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0, (low[2] + high[2]) / 2.0};
        FittedBox box = upright({c * m[0] - s * m[1], s * m[0] + c * m[1], m[2]}, {high[0] - low[0], high[1] - low[1], high[2] - low[2]}, yaw, n);
        std::size_t stray = 0;
        for (std::size_t p = 0; p < n; ++p) stray += !inside(box, &xyz[3 * p], *gap);
        box.points = n - stray;
        box.stray = stray;
        return box;
    }
    const auto plain = oriented_box(xyz);
    return upright(plain.center, plain.size, plain.yaw, n);
}

}  // namespace mapbarber::algo
