// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Automatic 3D box labeling (Labeling.track_boxes / track_again of the Python version's editor), without a window.
//
// Every box made or corrected by hand is a starting point: its object is followed through the frames shown, its
// points get its class and object number, and every frame gets a box. Frames stay mapped scans in their own (sensor)
// coordinates; only the points inside a search box are ever turned into world coordinates.
#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "mapbarber/algo/ground.hpp"
#include "mapbarber/algo/tracking.hpp"
#include "mapbarber/session/label_editor.hpp"

namespace mapbarber::labels {

struct AutoBoxSettings {  // the editor's defaults for a frame sequence
    double reach = 1.5;           // how far an object may move beyond what is expected (m)
    double gap = 0.5;             // points closer than this belong together (m)
    double accept = 0.6;          // a lower score makes labels and box a suggestion
    std::size_t min_points = 20;  // an object of fewer points is not looked for (a quarter of it while tracking)
    algo::GroundSettings ground{};
};

struct AutoBoxSummary {
    bool started = false;  // false: nothing to start from (no poses, no boxes, one frame, an empty box)
    std::size_t followed = 0, unsure = 0;
    std::size_t lost = 0;      // objects not found through to the end
    std::size_t released = 0;  // again(): points of the old track that lost their label
    int first = 0, last = 0;   // again(): the frames it covered
};

class AutoBoxes {
public:
    using Progress = std::function<void(std::size_t done, std::size_t total)>;

    // Works on the frames the editor shows; every run is one undo step of the editor.
    explicit AutoBoxes(session::LabelEditor& editor, const AutoBoxSettings& settings = {}) : editor_(editor), settings_(settings) {}

    // Changing how the ground is found makes it be found again.
    void set(const AutoBoxSettings& settings);
    const AutoBoxSettings& settings() const noexcept { return settings_; }

    // Forget what was found out about frames that are not shown any more.
    void trim();

    // Forwards in time (direction 1) or backwards (-1), from every box made by hand ("key"), up to the next such box
    // of the same object; without any, from the first frame that has boxes.
    AutoBoxSummary track(int direction, const Progress& progress = {});
    // Follow one box's object again both ways from `frame`, keeping the box as it is now: for a tracked box corrected
    // by hand. Points the old track gave the object and the new one does not lose their label.
    AutoBoxSummary again(std::size_t frame, std::size_t box, const Progress& progress = {});

    // Points labeled as a boxed object but more than half an object gap outside its box, per box shown.
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::uint32_t>> strays() const;
    // Unlabeled points above the ground that hang on to a boxed object but were left outside it.
    session::Points leftovers(const Progress& progress = {});
    // Gives those points to their objects and widens each box, in its own frame, to hold them. Returns the points.
    std::size_t take_leftovers(const Progress& progress = {});

private:
    std::vector<std::uint32_t> left_beside(std::size_t frame, const Box& box);
    session::Frame& at(std::size_t frame) { return editor_.document().frame(frame); }
    // Points of a frame above the ground, found when first needed.
    const memory::Buffer<std::uint32_t>& above_ground(std::size_t frame);
    // World coordinates of the points of a frame in `box` that stand above the ground and that `wanted` accepts.
    template <typename Wanted>
    algo::NearPoints points_in(std::size_t frame, const algo::UprightBox& box, Wanted wanted);
    algo::Scene scene_of(std::size_t frame, std::uint32_t number);
    std::vector<double> aside(std::size_t frame, const algo::UprightBox& world, const algo::Indices& members, double reach);
    void store(std::size_t frame, const algo::Track& track, std::uint16_t cls, std::uint32_t number, bool sure);
    bool soft(std::uint16_t cls) const;
    algo::FollowSettings follow() const;

    session::LabelEditor& editor_;
    AutoBoxSettings settings_;
    std::map<std::size_t, memory::Buffer<std::uint32_t>> above_;
};

}  // namespace mapbarber::labels
