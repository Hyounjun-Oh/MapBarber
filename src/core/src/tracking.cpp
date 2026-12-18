// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/algo/tracking.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <unordered_set>

#include "mapbarber/algo/box_fit.hpp"
#include "mapbarber/algo/clusters.hpp"

namespace mapbarber::algo {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTurnLimit = 12.0 * 0.017453292519943295;  // between two frames an object cannot spin far
constexpr std::size_t kWindow = 2;

using Flat = std::array<double, 2>;

std::array<Flat, 4> footprint(const UprightBox& box) {  // ground-plane corners, counter-clockwise
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
    std::array<Flat, 4> out;
    for (std::size_t k = 0; k < 4; ++k) {
        const double x = sx[k] * box.size[0] / 2, y = sy[k] * box.size[1] / 2;
        out[k] = {c * x - s * y + box.center[0], s * x + c * y + box.center[1]};
    }
    return out;
}

// The part of a convex polygon on the left of the line a -> b.
std::vector<Flat> clip(const std::vector<Flat>& polygon, const Flat& a, const Flat& b) {
    std::vector<Flat> out;
    const double ex = b[0] - a[0], ey = b[1] - a[1];
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Flat &p = polygon[i], &q = polygon[(i + 1) % polygon.size()];
        const double side_p = ex * (p[1] - a[1]) - ey * (p[0] - a[0]), side_q = ex * (q[1] - a[1]) - ey * (q[0] - a[0]);
        if (side_p >= 0) out.push_back(p);
        if (side_p * side_q < 0) {
            const double t = side_p / (side_p - side_q);
            out.push_back({p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t});
        }
    }
    return out;
}

double area(const std::vector<Flat>& polygon) {
    if (polygon.size() < 3) return 0.0;
    double one = 0, other = 0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto& next = polygon[(i + 1) % polygon.size()];
        one += polygon[i][0] * next[1], other += polygon[i][1] * next[0];
    }
    return 0.5 * std::abs(one - other);
}

UprightBox padded(UprightBox box, double least) {  // so a single flat face still has a volume to overlap
    for (auto& v : box.size) v = std::max(v, least);
    return box;
}

double round2(double value) {  // Python's round(value, 2): the nearest two-decimal number, ties to even
    char text[64];
    std::snprintf(text, sizeof text, "%.2f", value);
    return std::strtod(text, nullptr);
}

Eigen::Matrix4d pose_of(const UprightBox& box) {  // from the box's own frame to the world
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    Eigen::Matrix4d pose = Eigen::Matrix4d::Identity();
    pose(0, 0) = c, pose(0, 1) = -s, pose(1, 0) = s, pose(1, 1) = c;
    for (int a = 0; a < 3; ++a) pose(a, 3) = box.center[static_cast<std::size_t>(a)];
    return pose;
}

std::vector<double> to_local(const Eigen::Matrix4d& pose, Xyz points) {  // (points - t) @ R
    std::vector<double> out(points.size());
    for (std::size_t p = 0; p < points.size(); p += 3) {
        const double d[3] = {points[p] - pose(0, 3), points[p + 1] - pose(1, 3), points[p + 2] - pose(2, 3)};
        for (int a = 0; a < 3; ++a) out[p + static_cast<std::size_t>(a)] = d[0] * pose(0, a) + d[1] * pose(1, a) + d[2] * pose(2, a);
    }
    return out;
}

std::array<std::array<double, 3>, 2> bounds(Xyz points) {
    std::array<double, 3> low = {INFINITY, INFINITY, INFINITY}, high = {-INFINITY, -INFINITY, -INFINITY};
    for (std::size_t p = 0; p < points.size(); p += 3)
        for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], points[p + a]), high[a] = std::max(high[a], points[p + a]);
    return {low, high};
}

// x y z of the points whose mask is set.
std::vector<double> chosen(Xyz points, const std::vector<char>& mask) {
    std::vector<double> out;
    for (std::size_t p = 0; p < mask.size(); ++p)
        if (mask[p]) out.insert(out.end(), points.begin() + static_cast<std::ptrdiff_t>(3 * p), points.begin() + static_cast<std::ptrdiff_t>(3 * p + 3));
    return out;
}

double flat_distance(const std::array<double, 3>& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// `box` brought towards `to` by the share of the way that `reach` covers.
UprightBox closer(UprightBox box, const std::array<double, 3>& to, double reach, double* distance = nullptr) {
    const std::array<double, 3> apart = {to[0] - box.center[0], to[1] - box.center[1], to[2] - box.center[2]};
    const double far = flat_distance(apart), step = std::min(1.0, reach / std::max(far, 1e-9));
    for (std::size_t a = 0; a < 3; ++a) box.center[a] += apart[a] * step;
    if (distance) *distance = far;
    return box;
}
}  // namespace

double iou(const UprightBox& one, const UprightBox& other) {
    const auto start = footprint(one), corners = footprint(other);
    std::vector<Flat> shared(start.begin(), start.end());
    for (std::size_t i = 0; i < 4; ++i) {
        shared = clip(shared, corners[i], corners[(i + 1) % 4]);
        if (shared.empty()) return 0.0;
    }
    const double low = std::max(one.center[2] - one.size[2] / 2, other.center[2] - other.size[2] / 2);
    const double high = std::min(one.center[2] + one.size[2] / 2, other.center[2] + other.size[2] / 2);
    const double common = area(shared) * std::max(high - low, 0.0);
    const double total = one.size[0] * one.size[1] * one.size[2] + other.size[0] * other.size[1] * other.size[2] - common;
    return total > 0 ? common / total : 0.0;
}

UprightBox extent(const UprightBox& box, Xyz points) {
    const double c = std::cos(box.yaw), s = std::sin(box.yaw);
    std::array<double, 3> low = {INFINITY, INFINITY, INFINITY}, high = {-INFINITY, -INFINITY, -INFINITY}, middle;
    for (std::size_t p = 0; p < points.size(); p += 3) {
        const double ox = points[p] - box.center[0], oy = points[p + 1] - box.center[1];
        const double local[3] = {c * ox + s * oy, -s * ox + c * oy, points[p + 2] - box.center[2]};
        for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], local[a]), high[a] = std::max(high[a], local[a]);
    }
    UprightBox out = box;
    for (std::size_t a = 0; a < 3; ++a) middle[a] = (low[a] + high[a]) / 2, out.size[a] = std::max(high[a] - low[a], 1e-3);
    out.center[0] += c * middle[0] - s * middle[1], out.center[1] += s * middle[0] + c * middle[1], out.center[2] += middle[2];
    return out;
}

Indices thin(Xyz points, double cell) {
    struct Hash {
        std::size_t operator()(const std::array<std::int64_t, 3>& k) const noexcept {
            std::uint64_t h = 1469598103934665603ull;
            for (const auto v : k) h = (h ^ static_cast<std::uint64_t>(v)) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
            return static_cast<std::size_t>(h);
        }
    };
    std::unordered_set<std::array<std::int64_t, 3>, Hash> seen;
    seen.reserve(count(points));
    Indices out;
    for (std::size_t p = 0; p < count(points); ++p) {
        std::array<std::int64_t, 3> key;
        for (std::size_t a = 0; a < 3; ++a) key[a] = static_cast<std::int64_t>(std::floor(points[3 * p + a] / cell));
        if (seen.insert(key).second) out.push_back(static_cast<std::int64_t>(p));
    }
    return out;
}

Registration register_onto(Xyz source, Xyz target, const spatial::KdTree& tree, const std::vector<std::array<double, 3>>& normals,
                           double reach, std::optional<double> turn_limit, int rounds, double stiffness) {
    Registration out;
    const std::size_t n = count(source);
    if (n < 3 || count(target) < 3) return out;
    Eigen::Vector3d centre = Eigen::Vector3d::Zero();
    for (std::size_t p = 0; p < n; ++p) centre += Eigen::Vector3d(source[3 * p], source[3 * p + 1], source[3 * p + 2]);
    centre /= static_cast<double>(n);
    Eigen::Vector3d shift = Eigen::Vector3d::Zero();
    double turn = 0.0;
    std::vector<double> rotated(3 * n), moved(3 * n), distance(n);  // reused by every round
    std::vector<std::uint32_t> index(n);
    std::vector<std::size_t> paired, mutual;
    std::vector<double> partners;
    auto place = [&] {
        const double c = std::cos(turn), s = std::sin(turn);
        for (std::size_t p = 0; p < n; ++p) {
            const double x = source[3 * p] - centre[0], y = source[3 * p + 1] - centre[1], z = source[3 * p + 2] - centre[2];
            const double r[3] = {c * x - s * y, s * x + c * y, z};
            for (std::size_t a = 0; a < 3; ++a) rotated[3 * p + a] = r[a], moved[3 * p + a] = r[a] + centre[static_cast<int>(a)] + shift[static_cast<int>(a)];
        }
        paired.clear();
        for (std::size_t p = 0; p < n; ++p)
            if (tree.nearest(&moved[3 * p], 1, &index[p], &distance[p], reach)) paired.push_back(p);
    };
    for (int round = 0; round < rounds; ++round) {
        place();
        if (paired.size() < 3) break;
        // keep the pairs that choose each other, when there are enough of them
        partners.clear();
        for (const auto p : paired) partners.insert(partners.end(), {moved[3 * p], moved[3 * p + 1], moved[3 * p + 2]});
        const spatial::KdTree back(partners);
        mutual.clear();
        for (std::size_t i = 0; i < paired.size(); ++i) {
            std::uint32_t chosen_back;
            double unused;
            back.nearest(&target[3 * index[paired[i]]], 1, &chosen_back, &unused);
            if (chosen_back == i) mutual.push_back(paired[i]);
        }
        const auto& pairs = mutual.size() >= 3 ? mutual : paired;
        // Pairs far off the surface count less, by a measure that starts wide and narrows as the fit settles.
        const double width = std::max(0.5 * reach * std::pow(0.75, round), 0.03);
        Eigen::Matrix4d hessian = Eigen::Matrix4d::Zero();
        Eigen::Vector4d gradient = Eigen::Vector4d::Zero();
        double weights = 0;
        for (const auto p : pairs) {
            const auto& normal = normals[index[p]];
            const double* partner = &target[3 * index[p]];
            double residual = 0;
            for (std::size_t a = 0; a < 3; ++a) residual += normal[a] * (moved[3 * p + a] - partner[a]);
            const Eigen::Vector4d row(normal[0], normal[1], normal[2], normal[1] * rotated[3 * p] - normal[0] * rotated[3 * p + 1]);
            const double off = residual / width, weight = 1.0 / (1.0 + off * off);
            hessian.noalias() += weight * row * row.transpose();
            gradient.noalias() += weight * residual * row;
            weights += weight;
        }
        // A weak pull back to the start keeps movements the surfaces cannot tell from drifting.
        const double pull = stiffness * weights;
        const Eigen::Vector4d state(shift[0], shift[1], shift[2], turn);
        hessian.diagonal().array() += pull;
        const Eigen::Vector4d step = hessian.partialPivLu().solve(-(gradient + pull * state));
        shift += step.head<3>();
        turn += step[3];
        if (turn_limit) turn = std::clamp(turn, -*turn_limit, *turn_limit);
        if (step.head<3>().norm() < 1e-4 && std::abs(step[3]) < 1e-5 && width <= 0.03) break;
    }
    const double c = std::cos(turn), s = std::sin(turn);
    out.move(0, 0) = c, out.move(0, 1) = -s, out.move(1, 0) = s, out.move(1, 1) = c;
    out.move.block<3, 1>(0, 3) = centre + shift - out.move.block<3, 3>(0, 0) * centre;
    place();
    out.fitness = static_cast<double>(paired.size()) / static_cast<double>(n);
    if (!paired.empty()) {
        double squares = 0;
        for (const auto p : paired) squares += distance[p] * distance[p];
        out.rms = std::sqrt(squares / static_cast<double>(paired.size()));
    }
    return out;
}

bool Track::Cloud::near(const double* p, double within) const {
    std::uint32_t index;
    double distance;
    return tree.nearest(p, 1, &index, &distance, within) > 0;
}

Track::Track(const UprightBox& box, Xyz points, const TrackOptions& options, Xyz aside)
    : rigid_(options.rigid), fixed_(options.fixed && options.rigid), cell_(options.cell), gap_(options.gap),
      window_(options.rigid ? kWindow : 1), first_(pose_of(box)), start_(to_local(first_, points)) {
    for (std::size_t a = 0; a < 3; ++a) half_[a] = box.size[a] / 2.0;
    if (options.margin) {
        std::vector<char> near(count(start_));
        std::size_t kept = 0;
        for (std::size_t p = 0; p < near.size(); ++p) {
            near[p] = std::abs(start_[3 * p]) <= half_[0] + *options.margin && std::abs(start_[3 * p + 1]) <= half_[1] + *options.margin &&
                      std::abs(start_[3 * p + 2]) <= half_[2] + *options.margin;
            kept += static_cast<std::size_t>(near[p]);
        }
        if (kept >= 3) start_ = chosen(start_, near);
    }
    Vec3 size = {2.0 * half_[0], 2.0 * half_[1], 2.0 * half_[2]};
    if (count(start_) >= 3) {
        const auto [low, high] = bounds(start_);
        for (std::size_t a = 0; a < 3; ++a) size[a] = high[a] - low[a];
    }
    const double wide = 0.5 * std::max(size[0], size[1]) + 0.15;
    reach_of_body_ = {wide, wide, 0.5 * size[2] + 0.15};
    if (!aside.empty()) {
        // The same points in the object's own frame: what stood right beside it and may travel with it.
        const auto relative = to_local(first_, aside);
        std::vector<char> close_by(count(relative));
        for (std::size_t p = 0; p < close_by.size(); ++p)
            close_by[p] = std::abs(relative[3 * p]) <= half_[0] + 1.0 && std::abs(relative[3 * p + 1]) <= half_[1] + 1.0 &&
                          std::abs(relative[3 * p + 2]) <= half_[2] + 1.0;
        if (std::find(close_by.begin(), close_by.end(), 1) != close_by.end()) beside_ = std::make_shared<Cloud>(chosen(relative, close_by));
        aside_ = std::make_shared<Cloud>(std::vector<double>(aside.begin(), aside.end()));
    }
    restart();
}

void Track::restart() {
    before_ = aside_;
    recent_.assign(1, start_);
    const auto [low, high] = measure();
    low_ = low, high_ = high;
}

std::array<Track::Vec3, 2> Track::measure() const {
    const std::array<Vec3, 2> whole = {Vec3{-half_[0], -half_[1], -half_[2]}, half_};
    if (fixed_) return whole;
    std::vector<double> points;
    if (rigid_)
        for (const auto& part : recent_) points.insert(points.end(), part.begin(), part.end());
    else
        points = recent_.back();
    if (count(points) >= 8) {
        const auto kept = body(points, gap_);
        points = chosen(points, std::vector<char>(kept.begin(), kept.end()));
    }
    return count(points) < 3 ? whole : bounds(points);
}

UprightBox Track::box_at(const Eigen::Matrix4d& pose, const Vec3& low, const Vec3& high) const {
    UprightBox out;
    const Eigen::Vector3d middle((low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0, (low[2] + high[2]) / 2.0);
    const Eigen::Vector3d centre = pose.block<3, 3>(0, 0) * middle + pose.block<3, 1>(0, 3);
    for (std::size_t a = 0; a < 3; ++a) out.center[a] = centre[static_cast<int>(a)], out.size[a] = std::max(high[a] - low[a], 1e-3);
    out.yaw = std::atan2(pose(1, 0), pose(0, 0));
    return out;
}

UprightBox Track::box_in(int frame) const {
    const auto& [low, high] = extents_.at(frame);
    UprightBox box = box_at(poses_.at(frame), low, high);
    if (fixed_) return box;
    const Eigen::Vector3d travel = poses_.rbegin()->second.block<3, 1>(0, 3) - poses_.begin()->second.block<3, 1>(0, 3);
    const double distance = travel.head<2>().norm();
    if (distance > 1.0) {  // an object that travelled points the way it went
        const double along = (std::cos(box.yaw) * travel[0] + std::sin(box.yaw) * travel[1]) / distance;
        if (std::abs(along) < std::cos(kPi / 4)) std::swap(box.size[0], box.size[1]), box.yaw += kPi / 2.0;
        if (std::cos(box.yaw) * travel[0] + std::sin(box.yaw) * travel[1] < 0) box.yaw += kPi;
    }
    double turned = std::fmod(box.yaw + kPi, 2 * kPi);
    if (turned < 0) turned += 2 * kPi;
    box.yaw = turned - kPi;
    return box;
}

std::optional<Followed> Track::follow(const Eigen::Matrix4d& guess, const Scene& scene, const FollowSettings& settings, bool blind) {
    const double reach = settings.reach, gap = settings.gap;
    // ---- overlap: which group of points near the expected box is the object
    UprightBox expected = box_at(guess, low_, high_);
    UprightBox search = expected;
    search.size[0] += 2 * (reach + gap), search.size[1] += 2 * (reach + gap), search.size[2] += reach + gap;
    const NearPoints near = scene(search);
    const std::size_t n = near.ids.size();
    if (n < settings.least) return std::nullopt;
    const auto group = components(near.xyz, gap);
    std::vector<std::vector<double>> groups(static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1);
    for (std::size_t p = 0; p < n; ++p) {
        auto& members = groups[static_cast<std::size_t>(group[p])];
        members.insert(members.end(), {near.xyz[3 * p], near.xyz[3 * p + 1], near.xyz[3 * p + 2]});
    }
    double best_overlap = 0.0;
    std::optional<std::size_t> best;
    for (std::size_t number = 0; number < groups.size(); ++number) {
        if (count(groups[number]) < settings.least) continue;
        // The object may have moved up to `reach`: compare the boxes with that much of the gap closed, and prefer
        // the nearer of two equally good candidates.
        const UprightBox candidate = extent(expected, groups[number]);
        double distance = 0;
        const UprightBox brought = closer(expected, candidate.center, reach, &distance);
        const double overlap = iou(padded(brought, gap), padded(candidate, gap)) * (1.0 - 0.2 * std::min(distance / reach, 1.0));
        if (overlap > best_overlap) best = number, best_overlap = overlap;
    }
    if (!best) return std::nullopt;
    UprightBox grown = expected;
    for (auto& v : grown.size) v += 2 * gap;
    const InBox within(grown);
    std::vector<std::size_t> held(groups.size(), 0);
    for (std::size_t p = 0; p < n; ++p) held[static_cast<std::size_t>(group[p])] += within(near.xyz[3 * p], near.xyz[3 * p + 1], near.xyz[3 * p + 2]);
    std::vector<char> in_group(n);  // the candidate, with the pieces lying mostly inside the expected box
    for (std::size_t p = 0; p < n; ++p) {
        const auto number = static_cast<std::size_t>(group[p]);
        in_group[p] = number == *best || static_cast<double>(held[number]) / static_cast<double>(count(groups[number])) >= 0.5;
    }
    groups.clear();

    // ---- alignment: the candidate onto the object's points of the last frame or two
    std::vector<double> model;
    for (std::size_t k = recent_.size() - std::min(window_, recent_.size()); k < recent_.size(); ++k)
        model.insert(model.end(), recent_[k].begin(), recent_[k].end());
    model = gather(model, thin(model, cell_));
    const auto surface = normals(model, 12).normal;
    const spatial::KdTree tree(model);
    const auto seen = to_local(guess, chosen(near.xyz, in_group));
    const auto [seen_low, seen_high] = bounds(seen);
    const Eigen::Vector3d jump((low_[0] + high_[0]) / 2.0 - (seen_low[0] + seen_high[0]) / 2.0,
                               (low_[1] + high_[1]) / 2.0 - (seen_low[1] + seen_high[1]) / 2.0, 0.0);
    double fitness = 0, best_round = 0, best_rms = 0;
    Eigen::Matrix4d move = Eigen::Matrix4d::Identity();
    std::vector<double> placed(seen.size());
    for (int attempt = 0; attempt < (blind ? 2 : 1); ++attempt) {  // blind: also from the candidate's own position
        const Eigen::Vector3d start = attempt ? jump : Eigen::Vector3d(0, 0, 0);
        for (std::size_t p = 0; p < seen.size(); ++p) placed[p] = seen[p] + start[static_cast<int>(p % 3)];
        const auto coarse = register_onto(placed, model, tree, surface, std::max(2 * gap, 1.0), kTurnLimit);
        for (std::size_t p = 0; p < placed.size(); p += 3) {
            const Eigen::Vector3d q = coarse.move.block<3, 3>(0, 0) * Eigen::Vector3d(placed[p], placed[p + 1], placed[p + 2]) + coarse.move.block<3, 1>(0, 3);
            placed[p] = q[0], placed[p + 1] = q[1], placed[p + 2] = q[2];
        }
        const auto fine = register_onto(placed, model, tree, surface, std::max(gap / 2.0, 0.2), kTurnLimit / 3.0);
        const double rounded = round2(fine.fitness);
        if (attempt && !(rounded > best_round || (rounded == best_round && -fine.rms > -best_rms))) continue;
        best_round = rounded, best_rms = fine.rms, fitness = fine.fitness;
        move = fine.move * coarse.move;
        move.block<3, 1>(0, 3) += (move.block<3, 3>(0, 0) * start).eval();
    }
    const Eigen::Matrix4d pose = guess * move.inverse();

    // ---- which points are the object's
    const auto local = to_local(pose, near.xyz);
    const double snug = std::max(gap / 2.0, 0.1), far = std::max(3 * gap, reach);
    auto between = [&](std::size_t p, double grow) {
        for (std::size_t a = 0; a < 3; ++a)
            if (!(local[3 * p + a] >= low_[a] - grow && local[3 * p + a] <= high_[a] + grow)) return false;
        return true;
    };
    bool merged = false;
    for (std::size_t p = 0; p < n; ++p) merged = merged || (in_group[p] && !between(p, far));
    const UprightBox found_box = box_at(pose, low_, high_);
    if (blind) expected = closer(expected, found_box.center, reach);  // any movement up to `reach` counts as expected
    Followed out;
    out.pose = pose, out.fitness = fitness, out.merged = merged;
    out.iou = iou(padded(expected, gap), padded(found_box, gap));
    out.score = settings.weight * out.iou + (1.0 - settings.weight) * fitness;
    out.believed = out.score >= settings.trust;

    // The object takes the points on its surface, within its box.
    const double surface_reach = std::max(2.0 * gap_, 0.5), surface_off = std::max(gap_ / 3.0, 0.1);
    std::vector<char> taken(n);
    for (std::size_t p = 0; p < n; ++p) {
        std::uint32_t index;
        double distance;
        if (!between(p, snug) || !tree.nearest(&local[3 * p], 1, &index, &distance, surface_reach)) continue;
        double off = 0;
        for (std::size_t a = 0; a < 3; ++a) off += surface[index][a] * (local[3 * p + a] - model[3 * index + a]);
        taken[p] = std::abs(off) <= surface_off;
    }
    if (out.believed && !merged) {
        // A believed frame may add the rest of the group next to the box, where a new side comes into view; a moving
        // object only takes new points that moved with it.
        const Eigen::Matrix4d& from = last_ ? *last_ : guess;
        const double moved = (pose.block<2, 1>(0, 3) - from.block<2, 1>(0, 3)).norm(), grow = std::max(gap, moved);
        const bool check = before_ && moved > 2 * snug;
        for (std::size_t p = 0; p < n; ++p)
            if (in_group[p] && !taken[p] && between(p, grow) && !(check && before_->near(&near.xyz[3 * p], snug))) taken[p] = 1;
    }
    Vec3 middle;
    for (std::size_t a = 0; a < 3; ++a) middle[a] = (low_[a] + high_[a]) / 2.0;
    for (std::size_t p = 0; p < n; ++p) {
        if (!taken[p]) continue;
        if (aside_ && aside_->near(&near.xyz[3 * p], snug)) taken[p] = 0;        // stood beside it in the start frame
        else if (beside_ && beside_->near(&local[3 * p], snug)) taken[p] = 0;    // or travels along with it
        else if (!rigid_)  // a body changes its pose but hardly its size
            for (std::size_t a = 0; a < 3; ++a)
                if (!(std::abs(local[3 * p + a] - middle[a]) <= reach_of_body_[a])) taken[p] = 0;
    }
    std::vector<char> rest(n);
    for (std::size_t p = 0; p < n; ++p) {
        if (taken[p]) out.ids.push_back(near.ids[p]);
        out.left += static_cast<std::size_t>(in_group[p] && !taken[p]);
        rest[p] = !taken[p] && !in_group[p];
    }
    if (out.ids.size() < settings.least) return std::nullopt;
    if (out.believed) {  // only a believed frame becomes one the next is judged by
        auto mine = chosen(local, taken);
        if (count(mine) >= 8) {
            const auto kept = body(mine, gap);
            mine = chosen(mine, std::vector<char>(kept.begin(), kept.end()));
        }
        recent_.push_back(std::move(mine));
        if (recent_.size() > window_ + 1) recent_.pop_front();
        const auto [low, high] = measure();
        low_ = low, high_ = high;
        auto others = chosen(near.xyz, rest);
        before_ = others.empty() ? nullptr : std::make_shared<const Cloud>(std::move(others));
    }
    return out;
}

void Track::run(const std::vector<int>& frames, int start, const std::function<Scene(int frame)>& scene_of, const FollowSettings& settings,
                const std::vector<int>& directions, const std::function<void()>& on_frame) {
    const auto found_at = std::find(frames.begin(), frames.end(), start);
    if (found_at == frames.end()) throw std::invalid_argument("the start frame is not one of the frames");
    const auto at = found_at - frames.begin();
    gap_ = settings.gap;
    restart();
    poses_ = {{start, first_}}, results_.clear(), extents_ = {{start, {low_, high_}}};
    for (const int direction : directions) {
        restart();
        Eigen::Matrix4d pose = first_;
        Eigen::Vector3d shift = Eigen::Vector3d::Zero();
        for (auto index = at + direction; index >= 0 && index < static_cast<std::ptrdiff_t>(frames.size()); index += direction) {
            const int frame = frames[static_cast<std::size_t>(index)];
            Eigen::Matrix4d guess = pose;
            guess.block<3, 1>(0, 3) += shift;
            last_ = pose;
            auto found = follow(guess, scene_of(frame), settings, index == at + direction);
            if (on_frame) on_frame();
            if (!found || found->score < settings.lost) break;
            shift = found->pose.block<3, 1>(0, 3) - pose.block<3, 1>(0, 3);
            pose = found->pose;
            poses_[frame] = pose, extents_[frame] = {low_, high_};
            results_.insert_or_assign(frame, std::move(*found));
        }
    }
}

}  // namespace mapbarber::algo
