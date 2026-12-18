// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/clusters.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::algo {

namespace {

constexpr double kDegree = 3.14159265358979323846 / 180.0;

struct UnionFind {
    std::vector<std::int64_t> parent;
    explicit UnionFind(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    std::int64_t find(std::int64_t a) {
        while (parent[static_cast<std::size_t>(a)] != a) {
            parent[static_cast<std::size_t>(a)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(a)])];
            a = parent[static_cast<std::size_t>(a)];
        }
        return a;
    }
    void join(std::int64_t a, std::int64_t b) {
        a = find(a), b = find(b);
        if (a != b) parent[static_cast<std::size_t>(std::max(a, b))] = std::min(a, b);
    }
    // Labels 0, 1, … in order of each group's first member (scipy's numbering).
    std::vector<std::int64_t> labels() {
        std::vector<std::int64_t> label(parent.size(), -1), out(parent.size());
        std::int64_t next = 0;
        for (std::size_t i = 0; i < parent.size(); ++i) {
            const auto root = static_cast<std::size_t>(find(static_cast<std::int64_t>(i)));
            if (label[root] < 0) label[root] = next++;
            out[i] = label[root];
        }
        return out;
    }
};

double dot(const std::array<double, 3>& a, const std::array<double, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

std::vector<std::int64_t> cell_components(std::span<const std::int64_t> cells) {
    const std::size_t n = cells.size() / 3;
    if (n == 0) return {};
    std::int64_t low[3] = {INT64_MAX, INT64_MAX, INT64_MAX}, high[3] = {INT64_MIN, INT64_MIN, INT64_MIN};
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) low[a] = std::min(low[a], cells[3 * p + a]), high[a] = std::max(high[a], cells[3 * p + a]);
    std::int64_t span[3];
    for (int a = 0; a < 3; ++a) span[a] = high[a] - low[a] + 1 + 2;  // cells shifted to start at 1, plus a margin
    if (static_cast<double>(span[0]) * static_cast<double>(span[1]) * static_cast<double>(span[2]) >= 4.611686018427388e18)
        throw std::runtime_error("the points spread too far for this gap; use a larger value");
    std::vector<std::int64_t> code(n);
    for (std::size_t p = 0; p < n; ++p) {
        const std::int64_t x = cells[3 * p] - low[0] + 1, y = cells[3 * p + 1] - low[1] + 1, z = cells[3 * p + 2] - low[2] + 1;
        code[p] = (x * span[1] + y) * span[2] + z;
    }
    std::vector<std::int64_t> occupied(code);
    std::sort(occupied.begin(), occupied.end());
    occupied.erase(std::unique(occupied.begin(), occupied.end()), occupied.end());
    UnionFind groups(occupied.size());
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
                if (std::make_tuple(dx, dy, dz) <= std::make_tuple(0, 0, 0)) continue;  // 13 forward neighbours
                const std::int64_t step = (dx * span[1] + dy) * span[2] + dz;
                for (std::size_t c = 0; c < occupied.size(); ++c) {
                    const auto at = std::lower_bound(occupied.begin(), occupied.end(), occupied[c] + step);
                    if (at != occupied.end() && *at == occupied[c] + step)
                        groups.join(static_cast<std::int64_t>(c), at - occupied.begin());
                }
            }
    const auto label = groups.labels();
    std::vector<std::int64_t> out(n);
    for (std::size_t p = 0; p < n; ++p)
        out[p] = label[static_cast<std::size_t>(std::lower_bound(occupied.begin(), occupied.end(), code[p]) - occupied.begin())];
    return out;
}

std::vector<std::int64_t> components(Xyz xyz, double gap) {
    const std::size_t n = count(xyz);
    if (n == 0) return {};
    double low[3] = {INFINITY, INFINITY, INFINITY};
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) low[a] = std::min(low[a], xyz[3 * p + a]);
    std::vector<std::int64_t> cells(3 * n);
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) cells[3 * p + a] = static_cast<std::int64_t>(std::floor((xyz[3 * p + a] - low[a]) / gap));
    return cell_components(cells);
}

Indices cluster_at(Xyz xyz, std::size_t seed, double gap) {
    const auto group = components(xyz, gap);
    Indices out;
    for (std::size_t p = 0; p < group.size(); ++p)
        if (group[p] == group[seed]) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

Indices small_groups(Xyz xyz, double gap, std::size_t largest) {
    const auto group = components(xyz, gap);
    std::vector<std::size_t> sizes(group.empty() ? 0 : static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1);
    for (const auto g : group) ++sizes[static_cast<std::size_t>(g)];
    Indices out;
    for (std::size_t p = 0; p < group.size(); ++p)
        if (sizes[static_cast<std::size_t>(group[p])] <= largest) out.push_back(static_cast<std::int64_t>(p));
    return out;
}

Vote vote(std::span<const std::int64_t> groups, std::span<const std::uint16_t> cls, std::span<const std::uint16_t> priority,
          std::span<const std::uint16_t> dominant) {
    Vote out;
    out.groups.assign(groups.begin(), groups.end());
    std::sort(out.groups.begin(), out.groups.end());
    out.groups.erase(std::unique(out.groups.begin(), out.groups.end()), out.groups.end());
    out.winner.assign(out.groups.size(), 0);
    out.purity.assign(out.groups.size(), 1.0);
    // votes[(slot, class)]
    std::vector<std::pair<std::int64_t, std::uint16_t>> pairs;
    for (std::size_t p = 0; p < groups.size(); ++p)
        if (cls[p] != 0)
            pairs.emplace_back(std::lower_bound(out.groups.begin(), out.groups.end(), groups[p]) - out.groups.begin(), cls[p]);
    if (pairs.empty()) return out;
    std::sort(pairs.begin(), pairs.end());
    std::vector<std::int64_t> rank(65536, static_cast<std::int64_t>(priority.size() + dominant.size()));
    std::int64_t position = 0;
    for (const auto number : dominant) rank[number] = position++;
    for (const auto number : priority)
        if (std::find(dominant.begin(), dominant.end(), number) == dominant.end()) rank[number] = position++;
    auto is_dominant = [&](std::uint16_t number) { return std::find(dominant.begin(), dominant.end(), number) != dominant.end(); };
    std::size_t i = 0;
    while (i < pairs.size()) {
        const std::int64_t slot = pairs[i].first;
        std::size_t total = 0, best_votes = 0;
        std::uint16_t best = 0;
        std::int64_t best_weight = -1;
        while (i < pairs.size() && pairs[i].first == slot) {
            std::size_t j = i;
            while (j < pairs.size() && pairs[j] == pairs[i]) ++j;
            const std::uint16_t number = pairs[i].second;
            const std::size_t votes = j - i;
            total += votes;
            const std::int64_t weight = is_dominant(number) ? std::numeric_limits<std::int64_t>::max() / 2 : static_cast<std::int64_t>(votes);
            // more weight wins, then the better rank, then the lower class number (numpy lexsort order)
            if (weight > best_weight || (weight == best_weight && (rank[number] < rank[best] || (rank[number] == rank[best] && number < best)))) {
                best_weight = weight, best = number, best_votes = votes;
            }
            i = j;
        }
        out.winner[static_cast<std::size_t>(slot)] = best;
        out.purity[static_cast<std::size_t>(slot)] = static_cast<double>(best_votes) / static_cast<double>(total);
    }
    return out;
}

Indices plane_at(Xyz xyz, std::size_t seed, double radius, double tolerance) {
    const std::size_t n = count(xyz);
    const Eigen::Vector3d centre(xyz[3 * seed], xyz[3 * seed + 1], xyz[3 * seed + 2]);
    auto point = [&](std::size_t p) { return Eigen::Vector3d(xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]); };
    std::vector<std::size_t> near;
    for (std::size_t p = 0; p < n; ++p)
        if ((point(p) - centre).squaredNorm() <= radius * radius) near.push_back(p);
    if (near.size() < 3) return {static_cast<std::int64_t>(seed)};
    Eigen::Vector3d normal, mean;
    double offset = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        mean.setZero();
        for (const auto p : near) mean += point(p);
        mean /= static_cast<double>(near.size());
        Eigen::MatrixXd centred(near.size(), 3);
        for (std::size_t i = 0; i < near.size(); ++i) centred.row(static_cast<Eigen::Index>(i)) = (point(near[i]) - mean).transpose();
        Eigen::JacobiSVD<Eigen::MatrixXd> svd(centred, Eigen::ComputeThinV);
        normal = svd.matrixV().col(2);
        offset = normal.dot(mean);
        if (attempt == 0) {
            std::vector<std::size_t> wider;
            for (std::size_t p = 0; p < n; ++p)
                if (std::abs(point(p).dot(normal) - offset) <= tolerance && (point(p) - centre).squaredNorm() <= 9.0 * radius * radius)
                    wider.push_back(p);
            if (wider.size() < 3) break;
            near = wider;
        }
    }
    Indices inliers;
    for (std::size_t p = 0; p < n; ++p)
        if (std::abs(point(p).dot(normal) - offset) <= tolerance) inliers.push_back(static_cast<std::int64_t>(p));
    if (std::find(inliers.begin(), inliers.end(), static_cast<std::int64_t>(seed)) == inliers.end()) inliers.push_back(static_cast<std::int64_t>(seed));
    const auto local = gather(xyz, inliers);
    const auto group = components(local, std::max(radius / 2.0, 2.0 * tolerance));
    const std::size_t at = static_cast<std::size_t>(std::find(inliers.begin(), inliers.end(), static_cast<std::int64_t>(seed)) - inliers.begin());
    Indices out;
    for (std::size_t i = 0; i < inliers.size(); ++i)
        if (group[i] == group[at]) out.push_back(inliers[i]);
    return out;
}

Normals normals(Xyz xyz, std::size_t neighbours, const std::vector<std::uint32_t>* index_in, std::size_t k) {
    const std::size_t n = count(xyz);
    Normals out;
    out.normal.assign(n, {0.0, 0.0, 1.0});
    out.bend.assign(n, 0.0);
    std::vector<std::uint32_t> own;
    if (!index_in) {
        k = std::min(neighbours, n);
        if (k < 3) return out;
        const spatial::KdTree tree(xyz);
        own.resize(n * k);
        std::vector<double> distance(k);
        for (std::size_t p = 0; p < n; ++p) tree.nearest(&xyz[3 * p], k, &own[p * k], distance.data());
        index_in = &own;
    }
    const auto& index = *index_in;
    for (std::size_t p = 0; p < n; ++p) {
        Eigen::Vector3d mean = Eigen::Vector3d::Zero();
        for (std::size_t j = 0; j < k; ++j) {
            const std::size_t q = index[p * k + j];
            mean += Eigen::Vector3d(xyz[3 * q], xyz[3 * q + 1], xyz[3 * q + 2]);
        }
        mean /= static_cast<double>(k);
        Eigen::Matrix3d covariance = Eigen::Matrix3d::Zero();
        for (std::size_t j = 0; j < k; ++j) {
            const std::size_t q = index[p * k + j];
            const Eigen::Vector3d d = Eigen::Vector3d(xyz[3 * q], xyz[3 * q + 1], xyz[3 * q + 2]) - mean;
            covariance += d * d.transpose();
        }
        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(covariance);
        const auto& values = solver.eigenvalues();  // ascending
        const Eigen::Vector3d axis = solver.eigenvectors().col(0);
        out.normal[p] = {axis[0], axis[1], axis[2]};
        out.bend[p] = values[0] / std::max(values.sum(), 1e-30);
    }
    return out;
}

Indices grow(Xyz xyz, std::size_t seed, double step, double angle, double crease) {
    const std::size_t n = count(xyz);
    if (n < 2) return {static_cast<std::int64_t>(seed)};
    const auto surface = normals(xyz);
    const spatial::KdTree tree(xyz);
    const double least = std::cos(angle * kDegree);
    // Only the group of the seed is wanted: spread from it instead of joining every pair of the cloud.
    std::vector<bool> taken(n, false);
    Indices out{static_cast<std::int64_t>(seed)};
    taken[seed] = true;
    for (std::size_t next = 0; next < out.size(); ++next) {
        const auto p = static_cast<std::size_t>(out[next]);
        if (surface.bend[p] > crease) continue;
        for (const auto q : tree.within(&xyz[3 * p], step)) {
            if (taken[q] || surface.bend[q] > crease || std::abs(dot(surface.normal[p], surface.normal[q])) < least) continue;
            taken[q] = true;
            out.push_back(q);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Indices connected(Xyz xyz, std::size_t seed, double gap, std::optional<double> bend, double surface, std::size_t neighbours, std::span<const std::int64_t> cells) {
    const std::size_t n = count(xyz);
    const std::size_t k = std::min(neighbours, n);
    auto together = [&](const Indices& members) {
        if (!cells.empty()) {
            std::vector<std::int64_t> mine;
            mine.reserve(3 * members.size());
            for (const auto p : members) mine.insert(mine.end(), cells.begin() + 3 * p, cells.begin() + 3 * p + 3);
            return cell_components(mine);
        }
        const auto local = gather(xyz, members);
        return components(local, gap);
    };
    Indices all(n);
    std::iota(all.begin(), all.end(), 0);
    if (!bend || *bend >= 90.0 || k < 4) {
        const auto group = together(all);
        Indices out;
        for (std::size_t p = 0; p < n; ++p)
            if (group[p] == group[seed]) out.push_back(static_cast<std::int64_t>(p));
        return out;
    }
    const spatial::KdTree tree(xyz);
    std::vector<std::uint32_t> index(n * k);
    std::vector<double> distance(n * k);
    for (std::size_t p = 0; p < n; ++p) tree.nearest(&xyz[3 * p], k, &index[p * k], &distance[p * k]);
    const Normals found = normals(xyz, neighbours, &index, k);
    const auto& normal = found.normal;
    const double limit = std::cos(*bend * kDegree);

    // A thinned copy of the cloud stands in for "every point within gap" when asking whether directions agree.
    double low[3] = {INFINITY, INFINITY, INFINITY};
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) low[a] = std::min(low[a], xyz[3 * p + a]);
    std::vector<std::array<std::int64_t, 3>> fine(n);
    std::int64_t span[3] = {0, 0, 0};
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) {
            fine[p][a] = static_cast<std::int64_t>(std::floor((xyz[3 * p + a] - low[a]) / (gap / 3.0)));
            span[a] = std::max(span[a], fine[p][a] + 1);
        }
    if (static_cast<double>(span[0]) * static_cast<double>(span[1]) * static_cast<double>(span[2]) >= 4.611686018427388e18)
        throw std::runtime_error("the points spread too far for this gap; use a larger value");
    std::vector<std::pair<std::int64_t, std::size_t>> codes(n);
    for (std::size_t p = 0; p < n; ++p) codes[p] = {(fine[p][0] * span[1] + fine[p][1]) * span[2] + fine[p][2], p};
    std::stable_sort(codes.begin(), codes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    Indices sample;
    for (std::size_t i = 0; i < n; ++i)
        if (i == 0 || codes[i].first != codes[i - 1].first) sample.push_back(static_cast<std::int64_t>(codes[i].second));
    const auto sampled = gather(xyz, sample);
    const spatial::KdTree sample_tree(sampled);
    const std::size_t m = std::min<std::size_t>(24, sample.size());
    std::vector<std::vector<std::int64_t>> around(n);  // the sampled points within gap, nearest first
    std::vector<bool> smooth(n, false);
    {
        std::vector<std::uint32_t> got(m);
        std::vector<double> reach(m);
        for (std::size_t p = 0; p < n; ++p) {
            const std::size_t seen = sample_tree.nearest(&xyz[3 * p], m, got.data(), reach.data(), gap);
            std::size_t same_way = 0;
            for (std::size_t j = 0; j < seen; ++j) {
                const auto q = sample[got[j]];
                around[p].push_back(q);
                if (std::abs(dot(normal[static_cast<std::size_t>(q)], normal[p])) >= limit) ++same_way;
            }
            smooth[p] = seen >= 4 && static_cast<double>(same_way) >= 0.85 * static_cast<double>(seen);
        }
    }
    UnionFind patches(n);
    for (std::size_t p = 0; p < n; ++p)
        for (std::size_t j = 1; j < k; ++j) {
            const std::size_t q = index[p * k + j];
            if (distance[p * k + j] <= gap && std::abs(dot(normal[q], normal[p])) >= limit && smooth[p] && smooth[q])
                patches.join(static_cast<std::int64_t>(p), static_cast<std::int64_t>(q));
        }
    const auto patch = patches.labels();
    const std::size_t patch_count = n ? static_cast<std::size_t>(*std::max_element(patch.begin(), patch.end())) + 1 : 0;
    std::vector<std::array<double, 3>> lo(patch_count, {INFINITY, INFINITY, INFINITY}), hi(patch_count, {-INFINITY, -INFINITY, -INFINITY});
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) {
            auto& l = lo[static_cast<std::size_t>(patch[p])][a];
            auto& h = hi[static_cast<std::size_t>(patch[p])][a];
            l = std::min(l, xyz[3 * p + a]), h = std::max(h, xyz[3 * p + a]);
        }
    std::vector<bool> wide(n);
    for (std::size_t p = 0; p < n; ++p) {
        const auto g = static_cast<std::size_t>(patch[p]);
        const double dx = hi[g][0] - lo[g][0], dy = hi[g][1] - lo[g][1], dz = hi[g][2] - lo[g][2];
        wide[p] = smooth[p] && std::sqrt(dx * dx + dy * dy + dz * dz) >= surface;
    }
    std::vector<std::int64_t> home(n);
    for (std::size_t p = 0; p < n; ++p) home[p] = wide[p] ? patch[p] : -1;
    for (std::size_t p = 0; p < n; ++p) {
        if (wide[p]) continue;
        double best = INFINITY;
        std::int64_t best_q = -1;
        for (const auto q : around[p]) {
            if (!wide[static_cast<std::size_t>(q)]) continue;
            const auto& nq = normal[static_cast<std::size_t>(q)];
            const double off = std::abs((xyz[3 * p] - xyz[3 * q]) * nq[0] + (xyz[3 * p + 1] - xyz[3 * q + 1]) * nq[1] +
                                        (xyz[3 * p + 2] - xyz[3 * q + 2]) * nq[2]);
            if (off < best) best = off, best_q = q;  // argmin: the first of equals
        }
        if (best_q >= 0 && best <= 0.3 * gap) home[p] = patch[static_cast<std::size_t>(best_q)];
    }
    Indices out;
    if (home[seed] >= 0) {
        for (std::size_t p = 0; p < n; ++p)
            if (home[p] == home[seed]) out.push_back(static_cast<std::int64_t>(p));
        return out;
    }
    Indices rest;
    for (std::size_t p = 0; p < n; ++p)
        if (home[p] < 0) rest.push_back(static_cast<std::int64_t>(p));
    const auto group = together(rest);
    const std::size_t at = static_cast<std::size_t>(std::lower_bound(rest.begin(), rest.end(), static_cast<std::int64_t>(seed)) - rest.begin());
    for (std::size_t i = 0; i < rest.size(); ++i)
        if (group[i] == group[at]) out.push_back(rest[i]);
    return out;
}

Indices with_feet(Xyz xyz, Indices picked, Indices candidates, double reach) {
    for (int round = 0; round < 8; ++round) {
        if (candidates.empty() || picked.empty()) break;
        const auto anchor = gather(xyz, picked);
        const spatial::KdTree tree(anchor);
        Indices joined, rest;
        std::uint32_t index;
        double distance;
        for (const auto c : candidates)
            (tree.nearest(&xyz[3 * static_cast<std::size_t>(c)], 1, &index, &distance, reach) ? joined : rest).push_back(c);
        if (joined.empty()) break;
        picked.insert(picked.end(), joined.begin(), joined.end());
        candidates = std::move(rest);
    }
    return picked;
}

OrientedBox oriented_box(Xyz xyz) {
    const std::size_t n = count(xyz);
    double yaw = 0.0;
    double mx = 0, my = 0;
    for (std::size_t p = 0; p < n; ++p) mx += xyz[3 * p], my += xyz[3 * p + 1];
    mx /= static_cast<double>(n), my /= static_cast<double>(n);
    if (n > 2) {
        Eigen::MatrixXd flat(n, 2);
        for (std::size_t p = 0; p < n; ++p) flat(static_cast<Eigen::Index>(p), 0) = xyz[3 * p] - mx, flat(static_cast<Eigen::Index>(p), 1) = xyz[3 * p + 1] - my;
        Eigen::JacobiSVD<Eigen::MatrixXd> svd(flat, Eigen::ComputeThinV);
        const Eigen::Vector2d axis = svd.matrixV().col(0);
        yaw = std::atan2(axis[1], axis[0]);
    }
    const double c = std::cos(yaw), s = std::sin(yaw);
    double low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (std::size_t p = 0; p < n; ++p) {
        const double u = xyz[3 * p] * c + xyz[3 * p + 1] * s, v = -xyz[3 * p] * s + xyz[3 * p + 1] * c, z = xyz[3 * p + 2];
        low[0] = std::min(low[0], u), high[0] = std::max(high[0], u);
        low[1] = std::min(low[1], v), high[1] = std::max(high[1], v);
        low[2] = std::min(low[2], z), high[2] = std::max(high[2], z);
    }
    const double mu = (low[0] + high[0]) / 2, mv = (low[1] + high[1]) / 2, mz = (low[2] + high[2]) / 2;
    return {{c * mu - s * mv, s * mu + c * mv, mz}, {high[0] - low[0], high[1] - low[1], high[2] - low[2]}, yaw};
}

}  // namespace mapbarber::algo
