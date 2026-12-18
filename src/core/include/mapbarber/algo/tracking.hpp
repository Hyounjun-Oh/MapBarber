// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Following boxed objects from one LiDAR frame to the next (tracking.py of the Python version): box overlap first,
// then point alignment, as one score. Each frame is judged only by the frame or two before it.
//
// The scene is not handed over as a copy: the tracker asks for the points inside a search box, and whoever owns the
// frames (mapped scans, see labels/auto_boxes.hpp) answers with just those, in world coordinates.
// tracking.align is not ported: nothing in the application uses it.
#pragma once

#include <Eigen/Core>
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "mapbarber/algo/points.hpp"
#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::algo {

struct UprightBox {
    std::array<double, 3> center{}, size{};  // length along the heading, width, height
    double yaw = 0;
};

// boxes.inside for many points: within half the size + 1e-9 along the box's own axes.
class InBox {
public:
    explicit InBox(const UprightBox& box)
        : center_(box.center), half_{box.size[0] / 2 + 1e-9, box.size[1] / 2 + 1e-9, box.size[2] / 2 + 1e-9},
          c_(std::cos(box.yaw)), s_(std::sin(box.yaw)) {}
    bool operator()(double x, double y, double z) const noexcept {
        const double ox = x - center_[0], oy = y - center_[1], oz = z - center_[2];
        return std::abs(c_ * ox + s_ * oy) <= half_[0] && std::abs(-s_ * ox + c_ * oy) <= half_[1] && std::abs(oz) <= half_[2];
    }

private:
    std::array<double, 3> center_, half_;
    double c_, s_;
};

// Overlap of two upright boxes: shared volume over joint volume (0..1).
double iou(const UprightBox& one, const UprightBox& other);
// The box with the heading of `box` that just holds `points`.
UprightBox extent(const UprightBox& box, Xyz points);
// One point per cubic cell, the first of each, in their order: their indices.
Indices thin(Xyz points, double cell);

struct Registration {
    Eigen::Matrix4d move = Eigen::Matrix4d::Identity();
    double fitness = 0, rms = INFINITY;
};
// Fit `source` onto the surface of the points in `tree` (x y z in `target`, unit `normals`): a turn about z and a
// shift, at most `turn_limit` radians. fitness: share of source points that end with a partner within `reach`.
Registration register_onto(Xyz source, Xyz target, const spatial::KdTree& tree, const std::vector<std::array<double, 3>>& normals,
                           double reach, std::optional<double> turn_limit = std::nullopt, int rounds = 40, double stiffness = 0.02);

// The points of a frame that lie in a box: their numbers in the frame and x y z in world coordinates.
struct NearPoints {
    Indices ids;
    std::vector<double> xyz;
};
using Scene = std::function<NearPoints(const UprightBox& search)>;

struct TrackOptions {
    bool rigid = true;              // false: a body that changes shape (a walking person)
    double cell = 0.05;             // thinning of the points the next frame is fitted onto
    std::optional<double> margin;   // start points further than this outside the box are strays
    bool fixed = false;             // the box already has the right size and keeps it
    double gap = 0.2;
};
struct FollowSettings {
    double reach = 1.5, gap = 0.5;
    std::size_t least = 5;
    double weight = 0.5, trust = 0.6;
    double lost = 0.25;             // a score below this ends the track
};
struct Followed {
    Eigen::Matrix4d pose;
    Indices ids;                    // points of the object, as the scene numbers them
    double iou = 0, fitness = 0, score = 0;
    std::size_t left = 0;           // points of the same group that were not taken
    bool merged = false, believed = false;
};

class Track {
public:
    // `points`: the object in its start frame; `aside`: points that stood beside it there (both world coordinates).
    Track(const UprightBox& box, Xyz points, const TrackOptions& options = {}, Xyz aside = {});

    // Find the object in one frame, from where it is expected. Nothing overlapping: nullopt.
    std::optional<Followed> follow(const Eigen::Matrix4d& guess, const Scene& scene, const FollowSettings& settings, bool blind);
    // Through `frames` (in order) from `start`, in each direction (1, -1) in turn; `on_frame` after every frame tried.
    void run(const std::vector<int>& frames, int start, const std::function<Scene(int frame)>& scene_of, const FollowSettings& settings,
             const std::vector<int>& directions = {1, -1}, const std::function<void()>& on_frame = {});

    // The box of a frame from it and the one or two before; the heading is decided once for the whole track.
    UprightBox box_in(int frame) const;
    const std::map<int, Eigen::Matrix4d>& poses() const noexcept { return poses_; }
    const std::map<int, Followed>& results() const noexcept { return results_; }
    const std::map<int, std::array<std::array<double, 3>, 2>>& extents() const noexcept { return extents_; }

private:
    using Vec3 = std::array<double, 3>;
    // Points with a k-d tree over them; the tree views the points, so both move together.
    struct Cloud {
        std::vector<double> xyz;
        spatial::KdTree tree;
        explicit Cloud(std::vector<double> points) : xyz(std::move(points)), tree(xyz) {}
        bool near(const double* p, double within) const;
    };
    std::array<Vec3, 2> measure() const;
    UprightBox box_at(const Eigen::Matrix4d& pose, const Vec3& low, const Vec3& high) const;
    void restart();

    bool rigid_, fixed_;
    double cell_, gap_;
    std::size_t window_;
    Vec3 half_{}, reach_of_body_{}, low_{}, high_{};
    Eigen::Matrix4d first_;
    std::vector<double> start_;                 // the object in its own frame
    std::shared_ptr<const Cloud> aside_, beside_, before_;
    std::deque<std::vector<double>> recent_;    // the object in this frame and the one or two before
    std::optional<Eigen::Matrix4d> last_;
    std::map<int, Eigen::Matrix4d> poses_;
    std::map<int, Followed> results_;
    std::map<int, std::array<Vec3, 2>> extents_;
};

}  // namespace mapbarber::algo
