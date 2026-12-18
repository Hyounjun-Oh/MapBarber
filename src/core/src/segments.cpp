// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/segments.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <tuple>

#include "mapbarber/algo/clusters.hpp"

namespace mapbarber::algo {

namespace {

constexpr double kRadian = 180.0 / 3.14159265358979323846;
constexpr double kLargestColourStep = 441.6729559300637;  // sqrt(3) * 255

struct Edge {
    float weight;
    std::uint32_t a, b;
    bool barrier;  // a bend, a colour step or a crease: only small pieces cross it
};

struct Pieces {  // union-find with what the graph cut keeps of each piece
    std::vector<std::uint32_t> parent, size;
    std::vector<float> inside;  // the largest step inside a piece
    explicit Pieces(std::size_t n) : parent(n), size(n, 1), inside(n, 0.0f) { std::iota(parent.begin(), parent.end(), 0u); }
    std::uint32_t find(std::uint32_t a) {
        while (parent[a] != a) a = parent[a] = parent[parent[a]];
        return a;
    }
    std::uint32_t join(std::uint32_t a, std::uint32_t b, float weight) {
        if (size[a] < size[b]) std::swap(a, b);
        parent[b] = a, size[a] += size[b], inside[a] = std::max({inside[a], inside[b], weight});
        return a;
    }
};

}  // namespace

std::vector<std::int64_t> segments(Xyz xyz, std::span<const std::uint32_t> rgb, const SegmentSettings& settings) {
    const std::size_t n = count(xyz);
    if (n == 0) return {};
    if (!(settings.voxel > 0)) throw std::invalid_argument("the side of the cubes must be larger than 0");
    const bool colours = settings.colour > 0 && rgb.size() == n;
    // cubes: a code for each point, the occupied codes in order
    double low[3] = {INFINITY, INFINITY, INFINITY};
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) low[a] = std::min(low[a], xyz[3 * p + a]);
    std::int64_t span[3] = {0, 0, 0};
    std::vector<std::int64_t> cell(3 * n);
    for (std::size_t p = 0; p < n; ++p)
        for (int a = 0; a < 3; ++a) {
            cell[3 * p + a] = static_cast<std::int64_t>(std::floor((xyz[3 * p + a] - low[a]) / settings.voxel)) + 1;
            span[a] = std::max(span[a], cell[3 * p + a] + 2);
        }
    if (static_cast<double>(span[0]) * static_cast<double>(span[1]) * static_cast<double>(span[2]) >= 4.6e18)
        throw std::invalid_argument("the points spread too far for cubes this small: choose a smaller part, or larger cubes");
    std::vector<std::int64_t> code(n);
    for (std::size_t p = 0; p < n; ++p) code[p] = (cell[3 * p] * span[1] + cell[3 * p + 1]) * span[2] + cell[3 * p + 2];
    cell.clear(), cell.shrink_to_fit();
    std::vector<std::int64_t> occupied(code);
    std::sort(occupied.begin(), occupied.end());
    occupied.erase(std::unique(occupied.begin(), occupied.end()), occupied.end());
    const std::size_t cubes = occupied.size();
    std::vector<std::uint32_t> cube_of(n), points_in(cubes, 0);
    std::vector<double> centre(3 * cubes, 0.0), colour(colours ? 3 * cubes : 0, 0.0), square(6 * cubes, 0.0);
    for (std::size_t p = 0; p < n; ++p) {
        const auto c = static_cast<std::uint32_t>(std::lower_bound(occupied.begin(), occupied.end(), code[p]) - occupied.begin());
        cube_of[p] = c, ++points_in[c];
        for (int a = 0; a < 3; ++a) centre[3 * c + a] += xyz[3 * p + a];
        const double x = xyz[3 * p] - low[0], y = xyz[3 * p + 1] - low[1], z = xyz[3 * p + 2] - low[2];
        double* q = &square[6 * c];
        q[0] += x * x, q[1] += x * y, q[2] += x * z, q[3] += y * y, q[4] += y * z, q[5] += z * z;
        if (colours) colour[3 * c] += (rgb[p] >> 16) & 0xFF, colour[3 * c + 1] += (rgb[p] >> 8) & 0xFF, colour[3 * c + 2] += rgb[p] & 0xFF;
    }
    for (std::size_t c = 0; c < cubes; ++c)
        for (int a = 0; a < 3; ++a) {
            centre[3 * c + a] /= points_in[c];
            if (colours) colour[3 * c + a] /= points_in[c];
        }
    // the surface direction of each cube: from its own points when it has enough of them (a dense cloud: sharp at the
    // edges of objects), else from the cubes around it; and how much the surface bends inside it
    Normals surface = normals(centre, std::min(settings.neighbours, cubes));
    for (std::size_t c = 0; c < cubes; ++c) {
        if (points_in[c] < 6) continue;
        const double m = points_in[c];
        const Eigen::Vector3d mean(centre[3 * c] - low[0], centre[3 * c + 1] - low[1], centre[3 * c + 2] - low[2]);
        const double* q = &square[6 * c];
        Eigen::Matrix3d spread;
        spread << q[0] / m, q[1] / m, q[2] / m, q[1] / m, q[3] / m, q[4] / m, q[2] / m, q[4] / m, q[5] / m;
        spread -= mean * mean.transpose();
        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(spread);
        const Eigen::Vector3d value = solver.eigenvalues().cwiseMax(0.0);
        if (value[2] <= 0) continue;
        const Eigen::Vector3d axis = solver.eigenvectors().col(0);
        surface.normal[c] = {axis[0], axis[1], axis[2]};
        surface.bend[c] = value[0] / value.sum();
    }
    square.clear(), square.shrink_to_fit();
    // steps between touching cubes: how much the surface bends there, and the colour changes
    std::vector<Edge> edges;
    edges.reserve(cubes * 6);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
                if (std::make_tuple(dx, dy, dz) <= std::make_tuple(0, 0, 0)) continue;  // 13 forward neighbours
                const std::int64_t step = (dx * span[1] + dy) * span[2] + dz;
                for (std::size_t c = 0; c < cubes; ++c) {
                    const auto at = std::lower_bound(occupied.begin(), occupied.end(), occupied[c] + step);
                    if (at == occupied.end() || *at != occupied[c] + step) continue;
                    const auto d = static_cast<std::size_t>(at - occupied.begin());
                    const auto& u = surface.normal[c];
                    const auto& v = surface.normal[d];
                    const double bend = std::acos(std::min(1.0, std::abs(u[0] * v[0] + u[1] * v[1] + u[2] * v[2]))) * kRadian;
                    bool barrier = bend > settings.angle;
                    double weight = bend / settings.angle;
                    if (colours) {
                        const double change = std::hypot(colour[3 * c] - colour[3 * d], colour[3 * c + 1] - colour[3 * d + 1], colour[3 * c + 2] - colour[3 * d + 2]) /
                                              kLargestColourStep;
                        barrier = barrier || change > settings.colour;
                        weight += change / settings.colour;
                    }
                    if (settings.crease > 0) {  // a cube the surface folds in is an edge of something
                        const double fold = std::max(surface.bend[c], surface.bend[d]);
                        barrier = barrier || fold > settings.crease;
                        weight += fold / settings.crease;
                    }
                    edges.push_back({static_cast<float>(weight), static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(d), barrier});
                }
            }
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return std::tie(a.weight, a.a, a.b) < std::tie(b.weight, b.a, b.b); });
    Pieces pieces(cubes);
    std::vector<std::size_t> weight_of(cubes);  // points of each piece, at its root
    for (std::size_t c = 0; c < cubes; ++c) weight_of[c] = points_in[c];
    const auto k = static_cast<float>(settings.scale);
    for (const auto& edge : edges) {
        if (edge.barrier) continue;
        const auto a = pieces.find(edge.a), b = pieces.find(edge.b);
        if (a == b) continue;
        if (edge.weight <= std::min(pieces.inside[a] + k / static_cast<float>(pieces.size[a]), pieces.inside[b] + k / static_cast<float>(pieces.size[b]))) {
            const auto root = pieces.join(a, b, edge.weight);
            weight_of[root] = weight_of[a] + weight_of[b];
        }
    }
    // small pieces join the neighbour they step to most smoothly, also over a barrier: a piece that stays small is no
    // object, and two large pieces are never joined here
    for (const auto& edge : edges) {
        const auto a = pieces.find(edge.a), b = pieces.find(edge.b);
        if (a == b || (weight_of[a] >= settings.min_points && weight_of[b] >= settings.min_points)) continue;
        const auto root = pieces.join(a, b, edge.weight);
        weight_of[root] = weight_of[a] + weight_of[b];
    }
    // numbers in order of each piece's first point
    std::vector<std::int64_t> number(cubes, -1), out(n);
    std::int64_t next = 0;
    for (std::size_t p = 0; p < n; ++p) {
        const auto root = pieces.find(cube_of[p]);
        if (number[root] < 0) number[root] = next++;
        out[p] = number[root];
    }
    return out;
}

SegmentShape shape_of(Xyz xyz) {
    const std::size_t n = count(xyz);
    SegmentShape out;
    if (n < 3) return out.linear = 1.0, out;
    Eigen::Vector3d mean = Eigen::Vector3d::Zero();
    for (std::size_t p = 0; p < n; ++p) mean += Eigen::Vector3d(xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]);
    mean /= static_cast<double>(n);
    Eigen::Matrix3d covariance = Eigen::Matrix3d::Zero();
    for (std::size_t p = 0; p < n; ++p) {
        const Eigen::Vector3d d = Eigen::Vector3d(xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]) - mean;
        covariance += d * d.transpose();
    }
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(covariance);
    const Eigen::Vector3d value = solver.eigenvalues().cwiseMax(0.0).cwiseSqrt();  // ascending
    if (value[2] <= 0) return out.scatter = 1.0, out;
    out.linear = (value[2] - value[1]) / value[2];
    out.planar = (value[1] - value[0]) / value[2];
    out.scatter = value[0] / value[2];
    return out;
}

}  // namespace mapbarber::algo
