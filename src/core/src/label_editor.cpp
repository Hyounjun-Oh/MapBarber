// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/session/label_editor.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <map>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

#include "mapbarber/algo/box_fit.hpp"
#include "mapbarber/algo/clusters.hpp"
#include "mapbarber/algo/filters.hpp"
#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;

namespace {
constexpr std::uint32_t kSuggested = 0x80000000u;
constexpr std::size_t kSelectionSteps = 64, kSample = 2'000'000;

void add(Points& out, std::size_t frame, std::vector<std::uint32_t>&& ids) {
    if (!ids.empty()) out.push_back({frame, std::move(ids)});
}

std::vector<double> world_of(const Document& document, const Points& points);

template <typename Value>
Value most_common(std::vector<Value> values) {  // np.bincount(...).argmax(): the lowest of equals
    std::sort(values.begin(), values.end());
    Value best{};
    std::size_t most = 0;
    for (std::size_t from = 0; from < values.size();) {
        std::size_t to = from;
        while (to < values.size() && values[to] == values[from]) ++to;
        if (to - from > most) most = to - from, best = values[from];
        from = to;
    }
    return best;
}
}  // namespace

std::size_t count(const Points& points) noexcept {
    std::size_t total = 0;
    for (const auto& part : points) total += part.ids.size();
    return total;
}

// ---- frames

void LabelEditor::show(std::vector<std::size_t> frames) {
    clear_selection();
    selection_steps_.clear();
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    for (const auto frame : frames) document_.frame(frame);
    for (const auto frame : shown_)
        if (!std::binary_search(frames.begin(), frames.end(), frame)) document_.forget(frame);
    shown_ = std::move(frames);
}

Frame& LabelEditor::editable(std::size_t index) {
    Frame& frame = document_.frame(index);
    if (frame.size() >= kSuggested) throw std::runtime_error(document_.name(index) + ": too many points to label");
    if (frame.labels.empty()) frame.labels = memory::Buffer<std::uint32_t>::zeros(frame.size(), memory::Category::Labels);
    if (!frame.pending.size()) frame.pending = memory::BitSet(frame.size(), memory::Category::Labels);
    frame.edited = true;
    return frame;
}

template <typename Test>
Points LabelEditor::where(Test test) const {
    std::vector<std::vector<std::uint32_t>> found(shown_.size());
    const auto frames = static_cast<std::ptrdiff_t>(shown_.size());
#pragma omp parallel for schedule(dynamic)
    for (std::ptrdiff_t k = 0; k < frames; ++k) {
        const Frame& frame = const_cast<Document&>(document_).frame(shown_[static_cast<std::size_t>(k)]);  // loaded: only read
        auto& ids = found[static_cast<std::size_t>(k)];
        const std::size_t n = frame.size();
        for (std::size_t p = 0; p < n; ++p)
            if (!frame.gone(p) && test(frame, p)) ids.push_back(static_cast<std::uint32_t>(p));
    }
    Points out;
    for (std::size_t k = 0; k < found.size(); ++k) add(out, shown_[k], std::move(found[k]));
    return out;
}

Points LabelEditor::writable(const Points& points) const {
    Points out;
    for (const auto& part : points) {
        if (paint_frame && part.frame != *paint_frame) continue;
        const Frame& frame = const_cast<Document&>(document_).frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids) {
            const auto cls = frame.cls(p);
            if ((rule == Rule::Unlabeled && cls != labels::kUnlabeled) || (rule == Rule::Only && cls != rule_class) || locked.count(cls)) continue;
            ids.push_back(p);
        }
        add(out, part.frame, std::move(ids));
    }
    return out;
}

// ---- selection

void LabelEditor::mark(std::size_t index, const std::vector<std::uint32_t>& ids, bool on) {
    Frame& frame = document_.frame(index);
    if (!frame.selected.size()) frame.selected = memory::BitSet(frame.size(), memory::Category::Labels);
    for (const auto p : ids) {
        if (frame.selected.test(p) == on) continue;
        frame.selected.assign(p, on);
        on ? ++selected_ : --selected_;
    }
    changes_.frames.insert(index);
}

std::size_t LabelEditor::select(const Points& given, Select how, bool review) {
    Points points;
    for (const auto& part : given) {  // what is hidden cannot be selected
        const Frame& frame = document_.frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids)
            if (visible(frame, p)) ids.push_back(p);
        add(points, part.frame, std::move(ids));
    }
    if (how != Select::Remove && !review && labeling && rule != Rule::All) points = writable(points);  // shows just what will be labeled
    SelectionStep step{how, {}};
    if (how == Select::Replace) {
        step.points = selection();
        for (const auto& part : step.points) mark(part.frame, part.ids, false);
        for (const auto& part : points) mark(part.frame, part.ids, true);
        if (step.points.empty() && points.empty()) return 0;
    } else {
        const bool on = how == Select::Add;
        for (const auto& part : points) {
            const Frame& frame = document_.frame(part.frame);
            std::vector<std::uint32_t> ids;
            for (const auto p : part.ids)
                if (frame.chosen(p) != on) ids.push_back(p);
            add(step.points, part.frame, std::move(ids));
        }
        for (const auto& part : step.points) mark(part.frame, part.ids, on);
        if (step.points.empty()) return 0;
    }
    const std::size_t changed = how == Select::Replace ? count(points) : count(step.points);
    selection_steps_.push_back(std::move(step));
    if (selection_steps_.size() > kSelectionSteps) selection_steps_.pop_front();
    return changed;
}

bool LabelEditor::selection_back() {
    if (selection_steps_.empty()) return false;
    const SelectionStep step = std::move(selection_steps_.back());
    selection_steps_.pop_back();
    if (step.how == Select::Replace)
        for (const auto& part : selection()) mark(part.frame, part.ids, false);
    for (const auto& part : step.points) {
        const Frame& frame = document_.frame(part.frame);
        auto ids = part.ids;
        if (step.how != Select::Add) std::erase_if(ids, [&](std::uint32_t p) { return !visible(frame, p); });  // deleted or hidden since
        mark(part.frame, ids, step.how != Select::Add);
    }
    return true;
}

Points LabelEditor::selection() const {
    if (!selected_) return {};
    Points out;
    for (const auto index : shown_) {
        const Frame& frame = const_cast<Document&>(document_).frame(index);
        std::vector<std::uint32_t> ids;
        if (frame.selected.size()) frame.selected.for_each([&](std::size_t p) { ids.push_back(static_cast<std::uint32_t>(p)); });
        add(out, index, std::move(ids));
    }
    return out;
}

void LabelEditor::clear_selection() {
    if (selected_) select({}, Select::Replace, true);
}

void LabelEditor::select_all() { select(all(), Select::Replace); }

void LabelEditor::invert_selection() {
    select(where([this](const Frame& frame, std::size_t p) { return !frame.chosen(p) && visible(frame, p) && frame.local(p).allFinite(); }), Select::Replace);
}

void LabelEditor::set_clip(const Clip& clip) {
    if (clip == clip_) return;
    clip_ = clip, clipped_ = !clip.everything();
    if (!selected_ || !clipped_) return;
    for (const auto& part : selection()) {
        const Frame& frame = document_.frame(part.frame);
        auto ids = part.ids;
        std::erase_if(ids, [&](std::uint32_t p) { return visible(frame, p); });
        mark(part.frame, ids, false);
    }
}

// ---- finding points

namespace {
Points pick(const Points& points, const algo::Indices& at);
}

Points LabelEditor::inside(const Eigen::Vector3d& low, const Eigen::Vector3d& high, bool wanted) const {
    return where([&](const Frame& frame, std::size_t p) {
        const Eigen::Vector3d at = frame.world(p);
        return at.allFinite() && ((at.array() >= low.array()).all() && (at.array() <= high.array()).all()) == wanted && visible(frame, p);
    });
}

Points LabelEditor::outliers(std::size_t neighbours, double ratio) const {
    const Points shown = all();
    return pick(shown, algo::statistical_outliers(world_of(document_, shown), neighbours, ratio));
}
Points LabelEditor::sparse(double radius, std::size_t minimum) const {
    const Points shown = all();
    return pick(shown, algo::sparse_points(world_of(document_, shown), radius, minimum));
}
Points LabelEditor::surplus(double leaf) const {
    const Points shown = all();
    return pick(shown, algo::downsample_surplus(world_of(document_, shown), leaf));
}
Points LabelEditor::ground(const algo::GroundSettings& settings, bool wanted) const {
    Points out;
    for (auto& part : all()) {  // a frame's own road: poses a few centimetres apart would stack it in layers
        const auto under = algo::ground(world_of(document_, {part}), settings);
        std::vector<std::uint32_t> ids;
        for (std::size_t k = 0; k < part.ids.size(); ++k)
            if (under[k] == wanted) ids.push_back(part.ids[k]);
        add(out, part.frame, std::move(ids));
    }
    return out;
}

Points LabelEditor::all() const {
    return where([this](const Frame& frame, std::size_t p) { return visible(frame, p) && frame.local(p).allFinite(); });
}

Points LabelEditor::within(const Eigen::Vector3d& centre, double radius) const {
    std::map<const Frame*, Eigen::Vector3d> at;  // the centre among the points of each frame
    for (const auto index : shown_) {
        const Frame& frame = const_cast<Document&>(document_).frame(index);
        at[&frame] = frame.pose.block<3, 3>(0, 0).transpose() * (centre - frame.pose.block<3, 1>(0, 3)) - frame.origin;
    }
    std::vector<std::vector<std::uint32_t>> found(shown_.size());
    const auto frames = static_cast<std::ptrdiff_t>(shown_.size());
#pragma omp parallel for schedule(dynamic)
    for (std::ptrdiff_t k = 0; k < frames; ++k) {
        const Frame& frame = const_cast<Document&>(document_).frame(shown_[static_cast<std::size_t>(k)]);
        const Eigen::Vector3d c = at.find(&frame)->second, whole = c + frame.origin;
        if (((frame.bounds.low - whole).array() > radius).any() || ((whole - frame.bounds.high).array() > radius).any()) continue;
        const auto points = frame.points();
        for (std::size_t p = 0; p < points.size(); ++p) {
            const double x = points[p].x - c[0], y = points[p].y - c[1], z = points[p].z - c[2];
            if (x * x + y * y + z * z <= radius * radius && visible(frame, p)) found[static_cast<std::size_t>(k)].push_back(static_cast<std::uint32_t>(p));
        }
    }
    Points out;
    for (std::size_t k = 0; k < found.size(); ++k) add(out, shown_[k], std::move(found[k]));
    return out;
}

Points LabelEditor::with_class(std::uint16_t number) const {
    return where([number](const Frame& frame, std::size_t p) { return frame.cls(p) == number; });
}

Points LabelEditor::with_object(std::uint32_t number) const {
    return where([number](const Frame& frame, std::size_t p) { return frame.object(p) == number; });
}

Points LabelEditor::in_box(std::size_t index, std::size_t box) const {
    const Frame& frame = const_cast<Document&>(document_).frame(index);
    const labels::Box& wanted = frame.boxes.at(box);
    std::vector<std::uint32_t> ids;
    for (std::size_t p = 0; p < frame.size(); ++p) {
        const Eigen::Vector3d at = frame.local(p);
        if (!frame.gone(p) && labels::inside(wanted, at[0], at[1], at[2])) ids.push_back(static_cast<std::uint32_t>(p));
    }
    Points out;
    add(out, index, std::move(ids));
    return out;
}

Points LabelEditor::in_rectangle(const view::Camera& camera, double width, double height, Eigen::Vector2d a, Eigen::Vector2d b, bool front_only,
                                 double tolerance) const {
    const Eigen::Vector2d low = a.cwiseMin(b), high = a.cwiseMax(b);
    const Eigen::Matrix4d view = camera.view();
    const double f = height / 2 / std::tan(camera.angle * 3.14159265358979323846 / 360.0);
    struct Hit { std::uint32_t id; float x, y, depth; };
    std::vector<std::vector<Hit>> hits(shown_.size());
    const auto frames = static_cast<std::ptrdiff_t>(shown_.size());
#pragma omp parallel for schedule(dynamic)
    for (std::ptrdiff_t k = 0; k < frames; ++k) {
        const Frame& frame = const_cast<Document&>(document_).frame(shown_[static_cast<std::size_t>(k)]);
        const Eigen::Matrix4d place = view * frame.points_pose();
        const auto points = frame.points();
        for (std::size_t p = 0; p < points.size(); ++p) {
            const Eigen::Vector4d at = place * Eigen::Vector4d(points[p].x, points[p].y, points[p].z, 1.0);
            const double depth = -at[2];
            if (!(depth > 1e-9)) continue;
            const double x = width / 2 + at[0] / depth * f, y = height / 2 - at[1] / depth * f;
            if (x < low[0] || x > high[0] || y < low[1] || y > high[1] || !visible(frame, p)) continue;
            hits[static_cast<std::size_t>(k)].push_back({static_cast<std::uint32_t>(p), static_cast<float>(x), static_cast<float>(height - y), static_cast<float>(depth)});
        }
    }
    if (front_only) {
        // Only points close to the nearest one in each tile of three pixels: neighbours on one surface never hide each other.
        constexpr double kTile = 3.0;
        std::vector<float> depths;
        for (const auto& part : hits)
            for (const auto& hit : part) depths.push_back(hit.depth);
        if (!depths.empty()) {
            const std::size_t half = depths.size() / 2;
            std::nth_element(depths.begin(), depths.begin() + static_cast<std::ptrdiff_t>(half), depths.end());
            double median = depths[half];
            if (depths.size() % 2 == 0) median = (median + *std::max_element(depths.begin(), depths.begin() + static_cast<std::ptrdiff_t>(half))) / 2;
            const double footprint = 2.0 * kTile * std::max(median, 1e-6) * camera.pixel_angle(height);
            const auto tile = [&](const Hit& hit) { return static_cast<std::int64_t>(hit.x / kTile) * 100'000 + static_cast<std::int64_t>(hit.y / kTile); };
            std::unordered_map<std::int64_t, float> nearest;
            for (const auto& part : hits)
                for (const auto& hit : part) {
                    auto [at, fresh] = nearest.try_emplace(tile(hit), hit.depth);
                    if (!fresh) at->second = std::min(at->second, hit.depth);
                }
            for (auto& part : hits)
                std::erase_if(part, [&](const Hit& hit) { return hit.depth > nearest.find(tile(hit))->second + tolerance + footprint; });
        }
    }
    Points out;
    for (std::size_t k = 0; k < hits.size(); ++k) {
        std::vector<std::uint32_t> ids;
        for (const auto& hit : hits[k]) ids.push_back(hit.id);
        add(out, shown_[k], std::move(ids));
    }
    return out;
}

namespace {
std::vector<double> world_of(const Document& document, const Points& points) {
    std::vector<double> out;
    out.reserve(3 * count(points));
    for (const auto& part : points) {
        const Frame& frame = const_cast<Document&>(document).frame(part.frame);
        for (const auto p : part.ids) {
            const Eigen::Vector3d at = frame.world(p);
            out.insert(out.end(), {at[0], at[1], at[2]});
        }
    }
    return out;
}

// The points at positions `at` (in order) of the list that `points` stands for, one frame after the other.
Points pick(const Points& points, const algo::Indices& at) {
    Points out;
    std::size_t first = 0, next = 0;
    for (const auto& part : points) {
        std::vector<std::uint32_t> ids;
        for (; next < at.size() && static_cast<std::size_t>(at[next]) < first + part.ids.size(); ++next)
            ids.push_back(part.ids[static_cast<std::size_t>(at[next]) - first]);
        add(out, part.frame, std::move(ids));
        first += part.ids.size();
    }
    return out;
}
}  // namespace

SmartResult LabelEditor::smart(const Eigen::Vector3d& point, const SmartOptions& options) const {
    SmartResult out;
    const Points near = within(point, options.reach);
    out.near = count(near);
    if (!out.near) return out.why = SmartResult::Why::Nothing, out;
    if (out.near > kSmartLimit) return out.why = SmartResult::Why::TooMany, out;
    const auto xyz = world_of(document_, near);
    std::vector<std::size_t> groups;
    std::vector<bool> usable;
    groups.reserve(out.near), usable.reserve(out.near);
    for (const auto& part : near) {
        const Frame& frame = const_cast<Document&>(document_).frame(part.frame);
        for (const auto p : part.ids) {
            const auto cls = frame.cls(p);
            groups.push_back(part.frame);
            usable.push_back(rule == Rule::All || !((rule == Rule::Unlabeled && cls != labels::kUnlabeled) || (rule == Rule::Only && cls != rule_class) || locked.count(cls)));
        }
    }
    std::size_t seed = 0;
    double nearest = INFINITY;
    for (std::size_t p = 0; p < out.near; ++p) {
        const double x = xyz[3 * p] - point[0], y = xyz[3 * p + 1] - point[1], z = xyz[3 * p + 2] - point[2], d = x * x + y * y + z * z;
        if (d < nearest) nearest = d, seed = p;
    }
    if (!usable[seed]) return out.why = SmartResult::Why::Protected, out;
    algo::Indices found;
    if (options.mode == Smart::Object) {
        algo::SmartSettings settings;
        settings.clearance = options.clearance, settings.cell = options.cell, settings.slope = options.slope;
        settings.bend = options.bend, settings.gap = options.gap, settings.reach = options.reach;
        found = algo::smart_pick_object(xyz, seed, settings, usable, groups);
    } else {
        algo::Indices open;
        std::size_t start = 0;
        for (std::size_t p = 0; p < out.near; ++p) {
            if (!usable[p]) continue;
            if (p == seed) start = open.size();
            open.push_back(static_cast<std::int64_t>(p));
        }
        const auto local = algo::gather(xyz, open);
        for (const auto p : options.mode == Smart::Plane ? algo::plane_at(local, start, std::max(options.radius, 3 * options.flatness), options.flatness)
                                                         : algo::grow(local, start, options.gap, options.surface_bend))
            found.push_back(open[static_cast<std::size_t>(p)]);
    }
    std::sort(found.begin(), found.end());
    out.points = pick(near, found);
    return out;
}

Points LabelEditor::next_unlabeled(double gap) const {
    Points free = where([this](const Frame& frame, std::size_t p) { return frame.cls(p) == labels::kUnlabeled && visible(frame, p) && frame.local(p).allFinite(); });
    const std::size_t total = count(free);
    if (!total) return {};
    if (const std::size_t step = (total + kSample - 1) / kSample; step > 1) {
        algo::Indices some;
        for (std::size_t p = 0; p < total; p += step) some.push_back(static_cast<std::int64_t>(p));
        free = pick(free, some);
    }
    const auto group = algo::components(world_of(document_, free), gap);
    std::vector<std::size_t> sizes(static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1, 0);
    for (const auto g : group) ++sizes[static_cast<std::size_t>(g)];
    const auto biggest = std::max_element(sizes.begin(), sizes.end()) - sizes.begin();
    algo::Indices members;
    for (std::size_t p = 0; p < group.size(); ++p)
        if (group[p] == biggest) members.push_back(static_cast<std::int64_t>(p));
    return pick(free, members);
}

LabelEditor::Labelled LabelEditor::gather(bool only_labeled, const Points* within) const {
    Labelled out;
    const auto wanted = [&](const Frame& frame, std::size_t p) {
        const auto cls = frame.cls(p);
        return (!only_labeled || cls != labels::kUnlabeled) && visible(frame, p) && frame.local(p).allFinite();
    };
    if (within) {  // only these points: a part small enough to be taken whole
        for (const auto& part : *within) {
            const Frame& frame = const_cast<Document&>(document_).frame(part.frame);
            std::vector<std::uint32_t> ids;
            for (const auto p : part.ids)
                if (!frame.gone(p) && wanted(frame, p)) ids.push_back(p);
            add(out.points, part.frame, std::move(ids));
        }
    } else {
        out.points = where(wanted);
    }
    const std::size_t total = count(out.points);
    if (const std::size_t step = (total + kSample - 1) / kSample; step > 1) {
        algo::Indices some;
        for (std::size_t p = 0; p < total; p += step) some.push_back(static_cast<std::int64_t>(p));
        out.points = pick(out.points, some);
    }
    out.xyz = world_of(document_, out.points);
    for (const auto& part : out.points) {
        const Frame& frame = const_cast<Document&>(document_).frame(part.frame);
        for (const auto p : part.ids) out.cls.push_back(frame.cls(p)), out.frame.push_back(part.frame);
    }
    return out;
}

namespace {
// The positions k for which test(k) holds, worked out on all cores.
template <typename Test>
algo::Indices positions(std::size_t total, Test test) {
    std::vector<char> found(total, 0);
    const auto n = static_cast<std::ptrdiff_t>(total);
#pragma omp parallel for schedule(dynamic, 4096)
    for (std::ptrdiff_t k = 0; k < n; ++k) found[static_cast<std::size_t>(k)] = test(static_cast<std::size_t>(k));
    algo::Indices out;
    for (std::size_t k = 0; k < total; ++k)
        if (found[k]) out.push_back(static_cast<std::int64_t>(k));
    return out;
}
constexpr std::size_t kNeighbours = 8;
}  // namespace

Points LabelEditor::disagreeing() const {  // labels.disagreeing
    const Labelled some = gather(true);
    const std::size_t total = some.cls.size(), k = std::min(kNeighbours + 1, total);
    if (k < 2) return {};
    const spatial::KdTree tree(some.xyz);
    return pick(some.points, positions(total, [&](std::size_t p) {
        std::uint32_t index[kNeighbours + 1];
        double distance[kNeighbours + 1];
        tree.nearest(&some.xyz[3 * p], k, index, distance);
        std::size_t agree = 0;  // the first is the point itself
        for (std::size_t j = 1; j < k; ++j) agree += static_cast<std::size_t>(some.cls[index[j]] == some.cls[p]);
        return static_cast<double>(agree) / static_cast<double>(k - 1) < 0.5;
    }));
}

Points LabelEditor::conflicts(double radius) const {  // labels.conflicts
    const Labelled some = gather(true);
    const std::size_t total = some.cls.size(), k = std::min(kNeighbours + 1, total);
    if (k < 2) return {};
    const spatial::KdTree tree(some.xyz);
    return pick(some.points, positions(total, [&](std::size_t p) {
        std::uint32_t index[kNeighbours + 1];
        double distance[kNeighbours + 1];
        const std::size_t found = tree.nearest(&some.xyz[3 * p], k, index, distance, radius);
        for (std::size_t j = 0; j < found; ++j)
            if (some.cls[index[j]] != some.cls[p] && some.frame[index[j]] != some.frame[p]) return true;
        return false;
    }));
}

Points LabelEditor::islands(double gap, std::size_t largest) const {
    const Labelled some = gather(true);
    std::map<std::uint16_t, algo::Indices> classes;
    for (std::size_t p = 0; p < some.cls.size(); ++p) classes[some.cls[p]].push_back(static_cast<std::int64_t>(p));
    algo::Indices out;
    for (const auto& [_, members] : classes)
        for (const auto p : algo::small_groups(algo::gather(some.xyz, members), gap, largest)) out.push_back(members[static_cast<std::size_t>(p)]);
    std::sort(out.begin(), out.end());
    return pick(some.points, out);
}

std::optional<std::pair<Eigen::Vector3d, Eigen::Vector3d>> LabelEditor::bounds(const Points& points) const {
    view::Bounds out;
    for (const auto& part : points) {
        const Frame& frame = const_cast<Document&>(document_).frame(part.frame);
        for (const auto p : part.ids) out.add(frame.world(p));
    }
    if (out.empty()) return std::nullopt;
    return std::pair(out.low, out.high);
}

// ---- labels

std::size_t LabelEditor::write(std::size_t index, std::span<const std::uint32_t> ids, const std::function<std::uint32_t(std::size_t k, std::uint32_t before)>& word, bool pending) {
    Step step(*this);
    Frame& frame = editable(index);
    FrameLabels record{index, {}, frame.label_state};
    for (std::size_t k = 0; k < ids.size(); ++k) {
        const std::uint32_t p = ids[k], before = frame.labels[p], after = word(k, before);
        const bool was = frame.pending.test(p);
        if (after == before && was == pending) continue;
        record.old.push_back({p | (was ? kSuggested : 0u), before});
        frame.labels[p] = after;
        frame.pending.assign(p, pending);
    }
    const std::size_t changed = record.old.size();
    if (!changed) return 0;
    frame.label_state = ++states_;
    changes_.frames.insert(index);
    open_.bytes += changed * sizeof(Old);
    open_.parts.emplace_back(std::move(record));
    return changed;
}

std::size_t LabelEditor::assign(const Points& points, std::optional<std::uint16_t> cls, std::optional<std::uint32_t> object, bool pending) {
    if (object && *object > 0xFFFFu) throw std::runtime_error("no object number is left (65,535 at most)");
    Step step(*this);
    const std::uint32_t keep = (cls ? 0u : 0xFFFFu) | (object ? 0u : 0xFFFF0000u), put = (cls ? *cls : 0u) | (object ? *object << 16 : 0u);
    std::size_t changed = 0;
    for (const auto& part : points) changed += write(part.frame, part.ids, [&](std::size_t, std::uint32_t before) { return (before & keep) | put; }, pending);
    if (object && changed && top_object_) top_object_ = std::max(*top_object_, *object);
    return changed;
}

void LabelEditor::ensure_classes(const std::set<std::uint16_t>& numbers) {
    for (const auto number : numbers)
        if (number != labels::kUnlabeled && !document_.classes().contains(number)) edit_classes().set(number, "class " + std::to_string(number));
}

LabelEditor::Labeled LabelEditor::label(const Points& points, std::uint16_t number, bool own_object) {
    Points allowed;
    if (number == labels::kUnlabeled) {  // protection keeps points from being relabeled, never from being cleared
        const Rule kept = std::exchange(rule, Rule::All);
        const auto only = std::exchange(paint_frame, std::nullopt);
        allowed = writable(points);
        rule = kept, paint_frame = only;
    } else {
        allowed = writable(points);
    }
    Labeled out;
    out.kept = count(points) - count(allowed);
    std::optional<std::uint32_t> object;
    if (number == labels::kUnlabeled) object = 0;
    else if (own_object) object = next_object();
    out.changed = assign(allowed, number, object);
    return out;
}

LabelEditor::Labeled LabelEditor::label_selection(std::uint16_t number, bool own_object) {
    if (!selected_) return {};
    const Points points = selection();
    for (const auto& part : points) mark(part.frame, part.ids, false);
    selection_steps_.clear();
    return label(points, number, own_object);
}

std::uint32_t LabelEditor::next_object() {
    if (!top_object_) {  // once: every label and box of the sequence, so that a new object never takes a number in use
        std::uint32_t top = 0;
        for (std::size_t index = 0; index < document_.size(); ++index) {
            const bool held = document_.loaded(index);
            if (!held && !document_.labeled(index) && !document_.boxed(index)) continue;
            const Frame& frame = document_.frame(index);
            for (const auto word : frame.labels.span()) top = std::max(top, word >> 16);
            for (const auto& box : frame.boxes) top = std::max(top, box.instance);
            if (!held) document_.forget(index);
        }
        top_object_ = top;
    }
    return *top_object_ + 1;
}

std::size_t LabelEditor::suggestions() const {
    std::size_t total = 0;
    for (std::size_t index = 0; index < document_.size(); ++index)
        if (document_.loaded(index)) {
            const Frame& frame = const_cast<Document&>(document_).frame(index);
            if (!frame.pending.size()) continue;
            if (!frame.removed.size()) total += frame.pending.count();
            else frame.pending.for_each([&](std::size_t p) { total += !frame.removed.test(p); });
        }
    return total;
}

std::size_t LabelEditor::accept(double score) {
    Step step(*this);
    const std::size_t changed = assign(where([](const Frame& frame, std::size_t p) { return frame.suggested(p); }), std::nullopt, std::nullopt, false);
    std::size_t boxes = 0;
    for (const auto index : shown_) {
        const auto unsure = [&](const labels::Box& box) {
            return box.extra.value("score", 1.0) < score && !box.extra.value("accepted", false) && !box.extra.value("key", false);
        };
        const auto& found = document_.frame(index).boxes;
        if (std::none_of(found.begin(), found.end(), unsure)) continue;
        for (auto& box : edit_boxes(index))
            if (unsure(box)) box.extra["accepted"] = true, ++boxes;
    }
    return changed + boxes;
}

std::size_t LabelEditor::reject() {
    return assign(where([](const Frame& frame, std::size_t p) { return frame.suggested(p); }), labels::kUnlabeled, 0u, false);
}

std::size_t LabelEditor::fill_gaps(double radius, const Points* within) {  // labels.suggest
    const Labelled some = gather(false, within);
    algo::Indices labeled, empty;
    for (std::size_t p = 0; p < some.cls.size(); ++p) (some.cls[p] ? labeled : empty).push_back(static_cast<std::int64_t>(p));
    if (labeled.empty() || empty.empty()) return 0;
    const auto known = algo::gather(some.xyz, labeled);
    const spatial::KdTree tree(known);
    std::vector<std::uint16_t> guess(some.cls.size(), 0);
    const std::size_t k = std::min(kNeighbours, labeled.size());
    const auto n = static_cast<std::ptrdiff_t>(empty.size());
#pragma omp parallel for schedule(dynamic, 4096)
    for (std::ptrdiff_t e = 0; e < n; ++e) {
        const auto p = static_cast<std::size_t>(empty[static_cast<std::size_t>(e)]);
        std::uint32_t index[kNeighbours];
        double distance[kNeighbours];
        const std::size_t found = tree.nearest(&some.xyz[3 * p], k, index, distance, radius);
        std::vector<std::uint16_t> seen;
        for (std::size_t j = 0; j < found; ++j) seen.push_back(some.cls[static_cast<std::size_t>(labeled[index[j]])]);
        guess[p] = most_common(std::move(seen));
    }
    Step step(*this);
    const Points allowed = writable(some.points);
    std::size_t changed = 0, first = 0;
    for (const auto& part : some.points) {
        const auto found = std::find_if(allowed.begin(), allowed.end(), [&](const FramePoints& a) { return a.frame == part.frame; });
        std::vector<std::uint32_t> ids;
        std::vector<std::uint16_t> classes;
        for (std::size_t k2 = 0; k2 < part.ids.size(); ++k2)
            if (guess[first + k2] && found != allowed.end() && std::binary_search(found->ids.begin(), found->ids.end(), part.ids[k2])) ids.push_back(part.ids[k2]), classes.push_back(guess[first + k2]);
        changed += write(part.frame, ids, [&](std::size_t at, std::uint32_t before) { return (before & 0xFFFF0000u) | classes[at]; }, true);
        first += part.ids.size();
    }
    return changed;
}

LabelEditor::Carried LabelEditor::propagate(double radius, const Progress& progress, const std::function<bool()>& stop) {
    Carried out;
    std::set<std::uint16_t> still;
    for (const auto number : document_.classes().numbers())
        if (document_.classes().find(number)->role != labels::Role::Ignore) still.insert(number);
    const Points source = where([&](const Frame& frame, std::size_t p) { return still.count(frame.cls(p)) && !frame.suggested(p); });
    std::vector<std::uint16_t> cls;
    for (const auto& part : source)
        for (const auto p : part.ids) cls.push_back(document_.frame(part.frame).cls(p));
    const auto xyz = world_of(document_, source);
    std::vector<std::size_t> targets;
    for (std::size_t index = 0; index < document_.size(); ++index)
        if (!std::binary_search(shown_.begin(), shown_.end(), index)) targets.push_back(index);
    out.frames = targets.size();
    if (cls.empty()) return out;
    const spatial::KdTree tree(xyz);
    Step step(*this);
    for (std::size_t done = 0; done < targets.size(); ++done) {
        if (progress) progress(done, targets.size());
        if (stop && stop()) break;
        const Frame& frame = document_.frame(targets[done]);
        std::vector<std::uint16_t> guess(frame.size(), 0);
        const auto n = static_cast<std::ptrdiff_t>(frame.size());
#pragma omp parallel for schedule(dynamic, 4096)
        for (std::ptrdiff_t k = 0; k < n; ++k) {
            const auto p = static_cast<std::size_t>(k);
            if (frame.cls(p) != labels::kUnlabeled) continue;
            const Eigen::Vector3d at = frame.world(p);
            std::uint32_t index;
            double distance;
            if (at.allFinite() && tree.nearest(at.data(), 1, &index, &distance, radius)) guess[p] = cls[index];
        }
        std::vector<std::uint32_t> ids;
        for (std::size_t p = 0; p < guess.size(); ++p)
            if (guess[p]) ids.push_back(static_cast<std::uint32_t>(p));
        if (ids.empty()) document_.forget(targets[done]);
        else out.points += write(targets[done], ids, [&](std::size_t k, std::uint32_t before) { return (before & 0xFFFF0000u) | guess[ids[k]]; }, true);
    }
    return out;
}

LabelEditor::Carried LabelEditor::import_labels(const fs::path& path, const Progress& progress) {
    Carried out;
    std::error_code ec;
    const bool folder = fs::is_directory(path, ec);
    if (!folder && !fs::is_regular_file(path, ec)) throw std::runtime_error("cannot open " + path.string());
    Step step(*this);
    for (std::size_t index = 0; index < document_.size(); ++index) {
        if (progress) progress(index, document_.size());
        fs::path file = path;
        if (folder) {
            file.clear();
            for (const char* suffix : {".label", ".npz", ".npy", ".txt"})
                if (file.empty() && fs::is_regular_file(path / (document_.name(index) + suffix), ec)) file = path / (document_.name(index) + suffix);
        } else if (shown_.size() != 1 || shown_[0] != index) {
            continue;  // a single file: for the one frame shown
        }
        if (file.empty()) continue;
        const bool held = document_.loaded(index);
        const Frame& frame = document_.frame(index);
        io::Labels read;
        try {
            read = io::read_label_file(file, frame.size());
        } catch (const std::exception&) {
            if (!folder) throw;
            continue;
        }
        ++out.frames;
        std::vector<std::uint32_t> ids;
        std::set<std::uint16_t> numbers;
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (read.cls[p] && frame.cls(p) == labels::kUnlabeled && !frame.gone(p)) ids.push_back(static_cast<std::uint32_t>(p)), numbers.insert(read.cls[p]);
        if (ids.empty()) {
            if (!held) document_.forget(index);
            continue;
        }
        out.points += write(index, ids, [&](std::size_t k, std::uint32_t before) { return (before & 0xFFFF0000u) | read.cls[ids[k]]; }, true);
        ensure_classes(numbers);
    }
    if (!folder && !out.frames) throw std::runtime_error("show a single frame first: " + path.filename().string() + " holds the labels of one");
    return out;
}

// ---- objects

Points LabelEditor::scope(std::uint16_t active) const { return selected_ ? selection() : with_class(active); }

std::size_t LabelEditor::number_objects(const Points& points, const BoxOptions& options, Split& split) {
    // One number for every connected group of at least min_points, never across classes or frames: classes first.
    std::map<std::pair<std::uint16_t, std::size_t>, std::vector<std::uint32_t>> parts;
    for (const auto& part : points) {
        const Frame& frame = document_.frame(part.frame);
        for (const auto p : part.ids) parts[{frame.cls(p), part.frame}].push_back(p);
    }
    std::size_t changed = 0;
    std::uint32_t start = next_object();
    for (const auto& [key, ids] : parts) {
        const Points mine = {{key.second, ids}};
        const auto group = algo::components(world_of(document_, mine), options.gap);
        std::vector<std::vector<std::uint32_t>> members(static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1);
        for (std::size_t p = 0; p < ids.size(); ++p) members[static_cast<std::size_t>(group[p])].push_back(ids[p]);
        std::vector<std::uint32_t> none;
        for (auto& some : members) {
            if (some.size() < options.min_points) {
                split.small += some.size();
                none.insert(none.end(), some.begin(), some.end());
                continue;
            }
            ++split.objects;
            changed += assign({{key.second, std::move(some)}}, std::nullopt, start++);
        }
        if (!none.empty()) changed += assign({{key.second, std::move(none)}}, std::nullopt, 0u);
    }
    return changed;
}

LabelEditor::Split LabelEditor::split_objects(std::uint16_t active, const BoxOptions& options) {
    Split out;
    const Points points = scope(active);
    if (points.empty()) return out;
    Step step(*this);
    number_objects(points, options, out);
    return out;
}

std::size_t LabelEditor::merge_selection() { return selected_ ? assign(selection(), std::nullopt, next_object()) : 0; }

std::size_t LabelEditor::dissolve(const Points& points) {
    Step step(*this);
    std::set<std::uint32_t> gone;
    for (const auto& part : points)
        for (const auto p : part.ids)
            if (const auto number = document_.frame(part.frame).object(p)) gone.insert(number);
    const std::size_t changed = assign(points, std::nullopt, 0u);
    for (const auto index : shown_)
        for (const auto word : document_.frame(index).labels.span()) gone.erase(word >> 16);
    if (gone.empty()) return changed;
    for (const auto index : shown_) {
        const auto lost = [&](const labels::Box& box) { return gone.count(box.instance) > 0; };
        const auto& found = document_.frame(index).boxes;
        if (std::any_of(found.begin(), found.end(), lost)) std::erase_if(edit_boxes(index), lost);
    }
    return changed;
}

// ---- boxes

labels::Box LabelEditor::fitted(const Frame& frame, const std::vector<std::uint32_t>& ids, std::uint16_t cls, std::uint32_t object,
                                const BoxOptions& options, std::size_t& strays) const {
    std::vector<double> xyz;
    xyz.reserve(3 * ids.size());
    for (const auto p : ids) {
        const Eigen::Vector3d at = frame.local(p);
        xyz.insert(xyz.end(), {at[0], at[1], at[2]});
    }
    const auto fit = algo::fit(xyz, options.robust ? std::optional<double>(options.gap) : std::nullopt);
    strays += fit.stray;
    labels::Box box;
    box.cls = cls, box.instance = object, box.center = fit.center, box.size = fit.size, box.yaw = fit.yaw;
    box.extra["points"] = fit.points, box.extra["key"] = true;
    return box;
}

std::vector<labels::Box>& LabelEditor::edit_boxes(std::size_t index) {
    if (!depth_) throw std::logic_error("boxes are changed inside an undo step");
    Frame& frame = document_.frame(index);
    frame.edited = true;
    changes_.boxes = true;
    const bool kept = std::any_of(open_.parts.begin(), open_.parts.end(), [&](const auto& part) {
        const auto* boxes = std::get_if<FrameBoxes>(&part);
        return boxes && boxes->frame == index;
    });
    if (!kept) {
        open_.parts.emplace_back(FrameBoxes{index, frame.boxes, frame.box_state});
        open_.bytes += frame.boxes.size() * 1024;  // a box with its JSON record, roughly
        frame.box_state = ++states_;
    }
    return frame.boxes;
}

Made LabelEditor::boxes_for_objects(const BoxOptions& options) {
    Made out;
    Step step(*this);
    for (const auto index : shown_) {
        const Frame& frame = document_.frame(index);
        std::map<std::uint32_t, std::vector<std::uint32_t>> objects;
        for (std::size_t p = 0; p < frame.labels.size(); ++p)
            if (const auto number = frame.object(p); number && !frame.gone(p)) objects[number].push_back(static_cast<std::uint32_t>(p));
        if (objects.empty()) continue;
        std::vector<labels::Box> made;
        for (const auto& box : frame.boxes)
            if (!box.instance) made.push_back(box);
        for (const auto& [number, ids] : objects) {
            std::vector<std::uint16_t> classes;
            for (const auto p : ids) classes.push_back(frame.cls(p));
            made.push_back(fitted(frame, ids, most_common(std::move(classes)), number, options, out.strays));
            ++out.boxes;
        }
        edit_boxes(index) = std::move(made);
    }
    return out;
}

Made LabelEditor::boxes_for_class(std::uint16_t number, const BoxOptions& options) {
    Made out;
    const Points mine = with_class(number);
    if (mine.empty()) return out;
    Step step(*this);
    Points fresh;  // points without an object yet are told apart; objects numbered already stay as they are
    for (const auto& part : mine) {
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids)
            if (!document_.frame(part.frame).object(p)) ids.push_back(p);
        add(fresh, part.frame, std::move(ids));
    }
    Split split;
    if (!fresh.empty()) number_objects(fresh, options, split);
    for (const auto index : shown_) {
        const Frame& frame = document_.frame(index);
        std::map<std::uint32_t, std::vector<std::uint32_t>> objects;
        for (std::size_t p = 0; p < frame.labels.size(); ++p)
            if (frame.cls(p) == number && frame.object(p) && !frame.gone(p)) objects[frame.object(p)].push_back(static_cast<std::uint32_t>(p));
        std::vector<labels::Box> made;
        for (const auto& box : frame.boxes)
            if (box.cls != number || !box.instance) made.push_back(box);
        if (objects.empty() && made.size() == frame.boxes.size()) continue;
        for (const auto& [object, ids] : objects) made.push_back(fitted(frame, ids, number, object, options, out.strays)), ++out.boxes;
        edit_boxes(index) = std::move(made);
    }
    return out;
}

std::optional<std::pair<std::size_t, std::size_t>> LabelEditor::box_from_selection(const BoxOptions& options) {
    std::optional<std::pair<std::size_t, std::size_t>> last;
    Step step(*this);
    for (const auto& part : selection()) {
        if (part.ids.size() < 3) continue;
        const Frame& frame = document_.frame(part.frame);
        std::vector<std::uint16_t> classes;
        std::vector<std::uint32_t> objects;
        for (const auto p : part.ids) classes.push_back(frame.cls(p)), objects.push_back(frame.object(p));
        std::size_t strays = 0;
        auto box = fitted(frame, part.ids, most_common(std::move(classes)), most_common(std::move(objects)), options, strays);
        auto& boxes = edit_boxes(part.frame);
        boxes.push_back(std::move(box));
        last = {part.frame, boxes.size() - 1};
    }
    return last;
}

labels::Box LabelEditor::world_box(std::size_t index, std::size_t box) const {
    const Frame& frame = const_cast<Document&>(document_).frame(index);
    return labels::moved(frame.boxes.at(box), frame.pose);
}

bool LabelEditor::refit(std::size_t index, std::size_t at, const BoxOptions& options) {
    const Frame& frame = document_.frame(index);
    const labels::Box old = frame.boxes.at(at);
    std::vector<std::uint32_t> ids;
    if (old.instance)
        for (std::size_t p = 0; p < frame.labels.size(); ++p)
            if (frame.object(p) == old.instance && frame.cls(p) == old.cls && !frame.gone(p)) ids.push_back(static_cast<std::uint32_t>(p));
    if (ids.size() < 3) {  // no object of its own: the points it holds
        const auto held = in_box(index, at);
        ids = held.empty() ? std::vector<std::uint32_t>{} : held.front().ids;
    }
    if (ids.size() < 3) return false;
    Step step(*this);
    std::size_t strays = 0;
    auto box = fitted(frame, ids, old.cls, old.instance, options, strays);
    edit_boxes(index)[at] = std::move(box);
    return true;
}

void LabelEditor::set_box(std::size_t index, std::size_t at, const labels::Box& world) {
    Step step(*this);
    auto& box = edit_boxes(index).at(at);
    const labels::Box local = labels::moved(world, document_.frame(index).pose.inverse());
    box.center = local.center, box.yaw = local.yaw;
    for (std::size_t a = 0; a < 3; ++a) box.size[a] = std::max(local.size[a], 1e-3);
    box.extra.erase("score"), box.extra.erase("left");
    box.extra["key"] = true;
}

void LabelEditor::delete_box(std::size_t index, std::size_t at) {
    Step step(*this);
    auto& boxes = edit_boxes(index);
    boxes.erase(boxes.begin() + static_cast<std::ptrdiff_t>(at));
}

labels::ClassList& LabelEditor::edit_classes() {
    if (!depth_) throw std::logic_error("classes are changed inside an undo step");
    if (std::none_of(open_.parts.begin(), open_.parts.end(), [](const auto& part) { return std::holds_alternative<Classes>(part); })) {
        open_.parts.emplace_back(Classes{document_.classes(), class_state_});
        open_.bytes += 4096;
        class_state_ = ++states_;
    }
    changes_.classes = true;
    return document_.classes();
}

// ---- undo

void LabelEditor::settle(Record&& record) {
    record.booked = memory::Booking(memory::Category::Undo, record.bytes);
    undo_bytes_ += record.bytes;
    undo_.push_back(std::move(record));
    while (undo_bytes_ > undo_limit_ && undo_.size() > 1) undo_bytes_ -= undo_.front().bytes, undo_.pop_front();
}

void LabelEditor::close_step() {
    if (--depth_ || open_.empty()) return;
    for (const auto& record : redo_) undo_bytes_ -= record.bytes;
    redo_.clear();
    open_.number = ++steps_;
    settle(std::exchange(open_, {}));
}

void LabelEditor::toggle(const std::vector<std::uint32_t>& ids, bool gone) {
    Frame& frame = document_.frame(0);
    if (!frame.removed.size()) frame.removed = memory::BitSet(frame.size(), memory::Category::Labels);
    for (const auto p : ids) frame.removed.assign(p, gone);
    if (gone && selected_) mark(0, ids, false);
    changes_.frames.insert(0), frame.edited = true;
}

std::size_t LabelEditor::remove(const Points& points) {
    if (document_.sequence()) throw std::logic_error("frames of a sequence are never changed");
    Gone part{{}, document_.frame(0).point_state};
    for (const auto& some : points)
        for (const auto p : some.ids)
            if (!document_.frame(0).gone(p)) part.ids.push_back(p);
    const std::size_t count = part.ids.size();
    if (!count) return 0;
    const Step step(*this);
    toggle(part.ids, true);
    document_.frame(0).point_state = ++states_;
    open_.bytes += count * sizeof(std::uint32_t);
    open_.parts.emplace_back(std::move(part));
    return count;
}

std::size_t LabelEditor::removed() const {
    if (document_.sequence()) return 0;
    const Frame& frame = const_cast<Document&>(document_).frame(0);
    const auto& lost = document_.not_on_disk();
    std::size_t out = 0;
    if (frame.removed.size()) frame.removed.for_each([&](std::size_t p) { out += !lost.size() || !lost.test(p); });
    return out;
}

std::size_t LabelEditor::points_left() const {
    std::size_t out = 0;
    const Frame& frame = const_cast<Document&>(document_).frame(0);
    for (std::size_t p = 0; p < frame.size(); ++p) out += !frame.gone(p) && frame.local(p).allFinite();
    return out;
}

bool LabelEditor::swap_step(std::deque<Record>& from, std::deque<Record>& to, bool backwards) {
    if (depth_ || from.empty()) return false;
    Record record = std::move(from.back());
    from.pop_back();
    // Every part trades places with the state: a step taken back holds what is needed to make it again.
    const auto trade = [&](auto& part) {
        using Part = std::decay_t<decltype(part)>;
        if constexpr (std::is_same_v<Part, FrameLabels>) {
            Frame& frame = editable(part.frame);
            const auto one = [&](Old& old) {
                const std::uint32_t p = old.id & ~kSuggested;
                const bool was = frame.pending.test(p);
                std::swap(old.word, frame.labels[p]);
                frame.pending.assign(p, (old.id & kSuggested) != 0);
                old.id = p | (was ? kSuggested : 0u);
            };
            if (backwards) std::for_each(part.old.rbegin(), part.old.rend(), one);
            else std::for_each(part.old.begin(), part.old.end(), one);
            std::swap(part.state, frame.label_state);
            changes_.frames.insert(part.frame);
        } else if constexpr (std::is_same_v<Part, FrameBoxes>) {
            Frame& frame = document_.frame(part.frame);
            std::swap(part.boxes, frame.boxes), std::swap(part.state, frame.box_state);
            changes_.boxes = true;
        } else if constexpr (std::is_same_v<Part, Gone>) {
            toggle(part.ids, !backwards), std::swap(part.state, document_.frame(0).point_state);
        } else {
            std::swap(part.list, document_.classes()), std::swap(part.state, class_state_);
            changes_.classes = true;
        }
    };
    if (backwards)
        for (auto part = record.parts.rbegin(); part != record.parts.rend(); ++part) std::visit(trade, *part);
    else
        for (auto& part : record.parts) std::visit(trade, part);
    to.push_back(std::move(record));
    return true;
}

// ---- saving

std::set<std::size_t> LabelEditor::dirty_frames() const {
    std::set<std::size_t> out;
    for (std::size_t index = 0; index < document_.size(); ++index) {
        if (!document_.loaded(index)) continue;
        const Frame& frame = const_cast<Document&>(document_).frame(index);
        if (frame.label_state != frame.saved_labels || frame.box_state != frame.saved_boxes || frame.point_state != frame.saved_points) out.insert(index);
    }
    return out;
}

bool LabelEditor::dirty() const { return class_state_ != saved_classes_ || !dirty_frames().empty(); }

namespace {
std::vector<std::uint32_t> left_of(const Frame& frame) {  // neither deleted nor a hole in an organised cloud
    std::vector<std::uint32_t> out;
    for (std::size_t p = 0; p < frame.size(); ++p)
        if (!frame.gone(p) && frame.local(p).allFinite()) out.push_back(static_cast<std::uint32_t>(p));
    return out;
}
bool holds_labels(io::Format format) { return format == io::Format::Pcd || format == io::Format::Ply || format == io::Format::Xyz || format == io::Format::Las; }
}  // namespace

std::vector<std::string> LabelEditor::losses(const fs::path& path) const {
    if (document_.sequence()) return {};
    const auto table = document_.records();
    auto out = io::cloud_fields(table, io::format_of_extension(path)).second;
    if (table.ply_elements) out.insert(out.end(), table.ply_elements->begin(), table.ply_elements->end());
    return out;
}

void LabelEditor::save_as(const fs::path& path) {
    if (document_.sequence()) throw std::logic_error("a sequence keeps its labels in its work folder");
    if (document_.wide_objects())
        throw std::runtime_error(document_.title() + " holds object numbers past 65,535, which the C++ version would cut off; nothing was written");
    Frame& frame = document_.frame(0);
    const auto rows = left_of(frame);
    if (rows.empty()) throw std::runtime_error("every point is deleted: there is nothing to save");
    const auto format = io::format_of_extension(path);
    auto cls = memory::Buffer<std::uint16_t>::uninitialized(rows.size(), memory::Category::Scratch);
    auto object = memory::Buffer<std::uint32_t>::uninitialized(rows.size(), memory::Category::Scratch);
    bool any = false;
    for (std::size_t k = 0; k < rows.size(); ++k) cls[k] = frame.cls(rows[k]), object[k] = frame.object(rows[k]), any = any || cls[k] || object[k];
    io::RecordTable whole = document_.records();
    if (whole.size() != frame.size()) throw std::runtime_error(document_.title() + " has changed on disk");
    if (any && holds_labels(format)) {  // into all records: those of deleted points must have the same fields
        auto all_cls = memory::Buffer<std::uint16_t>::uninitialized(frame.size(), memory::Category::Scratch);
        auto all_objects = memory::Buffer<std::uint32_t>::uninitialized(frame.size(), memory::Category::Scratch);
        for (std::size_t p = 0; p < frame.size(); ++p) all_cls[p] = frame.cls(p), all_objects[p] = frame.object(p);
        if (std::all_of(object.begin(), object.end(), [](auto v) { return v == 0; })) std::fill(all_objects.begin(), all_objects.end(), 0u);
        whole = io::with_labels(whole, all_cls.span(), all_objects.span());
    }
    io::save_cloud(path, whole.take(rows), format);
    std::error_code ec;
    const fs::path labels_file = path.string() + ".labels.npz", boxes_file = path.string() + ".boxes.json";
    if (!frame.boxes.empty() || fs::is_regular_file(boxes_file, ec)) labels::save_boxes(boxes_file, frame.boxes, document_.classes());
    if (any && (!holds_labels(format) || fs::is_regular_file(labels_file, ec))) io::write_label_file(labels_file, cls.span(), object.span());
    else if (!any && fs::is_regular_file(labels_file, ec)) fs::remove(labels_file, ec);  // of points that are labeled no more
    if (any) document_.classes().save(path.string() + ".labels.yaml");
    auto left = memory::BitSet(frame.size(), memory::Category::Scratch);
    for (const auto p : rows) left.set(p);
    document_.moved(path, whole, left);
    frame.saved_labels = frame.label_state, frame.saved_boxes = frame.box_state, frame.saved_points = frame.point_state;
    saved_classes_ = class_state_;
}

void LabelEditor::save(bool inside) {
    if (!document_.sequence() && (document_.frame(0).point_state != document_.frame(0).saved_points || document_.not_on_disk().size()))
        return save_as(document_.path());  // the cloud itself changes
    if (document_.wide_objects())
        throw std::runtime_error(document_.title() + " holds object numbers past 65,535, which the C++ version would cut off; nothing was written");
    const auto parts = [](const Frame& frame) {
        io::Labels out{memory::Buffer<std::uint16_t>::uninitialized(frame.size(), memory::Category::Scratch),
                       memory::Buffer<std::uint32_t>::uninitialized(frame.size(), memory::Category::Scratch)};
        for (std::size_t p = 0; p < frame.size(); ++p) out.cls[p] = frame.cls(p), out.inst[p] = frame.object(p);
        return out;
    };
    const frames::Sequence* sequence = document_.sequence();
    const auto& classes = document_.classes();
    if (sequence) {
        for (const auto index : dirty_frames()) {
            Frame& frame = document_.frame(index);
            if (frame.label_state != frame.saved_labels) {
                const fs::path path = sequence->label_path(index);
                fs::create_directories(path.parent_path());
                const auto own = parts(frame);
                io::write_label_file(path, own.cls.span(), own.inst.span());
                frame.saved_labels = frame.label_state;
            }
            if (frame.box_state != frame.saved_boxes) {
                const fs::path path = sequence->box_path(index);
                fs::create_directories(path.parent_path());
                labels::save_boxes(path, frame.boxes, classes, document_.name(index));
                frame.saved_boxes = frame.box_state;
            }
        }
        fs::create_directories(sequence->class_file().parent_path());
        classes.save(sequence->class_file());
    } else {
        const std::string path = document_.path();
        Frame& frame = document_.frame(0);
        const auto own = parts(frame);
        if (inside) io::save_cloud(path, io::with_labels(io::read_cloud(path), own.cls.span(), own.inst.span()));
        std::error_code ec;
        if (!inside || fs::is_regular_file(path + ".labels.npz", ec)) io::write_label_file(path + ".labels.npz", own.cls.span(), own.inst.span());
        if (!frame.boxes.empty() || fs::is_regular_file(path + ".boxes.json", ec)) labels::save_boxes(path + ".boxes.json", frame.boxes, classes);
        classes.save(path + ".labels.yaml");
        frame.saved_labels = frame.label_state, frame.saved_boxes = frame.box_state;
    }
    saved_classes_ = class_state_;
}

bool LabelEditor::save_labels_only() {
    if (document_.sequence()) return save(), true;
    const Frame& frame = document_.frame(0);
    if (frame.point_state != frame.saved_points || document_.not_on_disk().size()) return false;
    save(false);
    return true;
}

namespace {
double six_places(double value) {  // Python's round(value, 6): the decimal rounding of the exact value, read back
    char text[64];
    std::snprintf(text, sizeof text, "%.6f", value);
    return std::strtod(text, nullptr);
}
}  // namespace

nlohmann::ordered_json LabelEditor::boxes_shown() const {
    nlohmann::ordered_json rows = nlohmann::ordered_json::array();
    for (const auto index : shown_) {
        const Frame& frame = const_cast<Document&>(document_).frame(index);
        for (const auto& box : frame.boxes) {
            const labels::Box world = document_.sequence() ? labels::moved(box, frame.pose) : box;
            nlohmann::ordered_json row;
            row["class"] = world.cls;
            row["name"] = document_.classes().name(world.cls);
            row["instance"] = world.instance;
            for (const char* key : {"center", "size"}) {
                const auto& v = std::string(key) == "center" ? world.center : world.size;
                row[key] = {six_places(v[0]), six_places(v[1]), six_places(v[2])};
            }
            row["yaw"] = six_places(world.yaw);
            row["points"] = box.extra.contains("points") ? box.extra["points"] : nlohmann::ordered_json(0);
            rows.push_back(std::move(row));
        }
    }
    return {{"boxes", std::move(rows)}};
}

namespace {
// A single cloud, as a sequence of one frame called 000000.
class SingleCloud : public frames::Sequence {
public:
    SingleCloud(const Document& document, std::vector<std::uint32_t> left) : document_(document), left_(std::move(left)) {
        const fs::path path = document.path();
        folder_ = scan_folder_ = work_folder_ = fs::absolute(path).parent_path();
        paths_ = {fs::absolute(path)}, names_ = {"000000"}, title_ = path.stem().string();
    }
    frames::KittiCalibration kitti_calibration(std::optional<std::size_t>) const override { return frames::default_calibration(); }
    io::RecordTable load(std::size_t) const override { return document_.records().take(left_); }

private:
    const Document& document_;
    std::vector<std::uint32_t> left_;
};
}  // namespace

exporting::ExportSummary LabelEditor::export_to(const fs::path& folder, const exporting::Wanted& given, double accept, const Progress& progress) {
    exporting::Wanted wanted = given;
    const SingleCloud* single = nullptr;
    std::unique_ptr<SingleCloud> own;
    std::vector<std::uint32_t> rows;  // of a single cloud: the points left
    if (!document_.sequence()) rows = left_of(document_.frame(0)), own = std::make_unique<SingleCloud>(document_, rows), single = own.get(), wanted.tracking = wanted.tracklets = false;
    const frames::Sequence& sequence = single ? static_cast<const frames::Sequence&>(*single) : *document_.sequence();
    exporting::Source source;
    source.labels = [&](std::size_t index, std::size_t points, std::size_t& left_out) {
        const bool held = document_.loaded(index);
        const Frame& frame = document_.frame(index);
        if ((single ? rows.size() : frame.size()) != points) throw std::runtime_error(document_.name(index) + " has changed on disk");
        io::Labels out{memory::Buffer<std::uint16_t>::uninitialized(points, memory::Category::Scratch), memory::Buffer<std::uint32_t>::uninitialized(points, memory::Category::Scratch)};
        for (std::size_t k = 0; k < points; ++k) {
            const std::size_t p = single ? rows[k] : k;
            const bool keep = wanted.pending || !frame.suggested(p);
            left_out += static_cast<std::size_t>(!keep);
            out.cls[k] = keep ? frame.cls(p) : labels::kUnlabeled, out.inst[k] = keep ? frame.object(p) : 0u;
        }
        if (!held) document_.forget(index);
        return out;
    };
    source.boxes = [&](std::size_t index) {
        const bool held = document_.loaded(index);
        auto out = document_.frame(index).boxes;
        if (!held) document_.forget(index);
        return out;
    };
    source.progress = progress;
    return exporting::export_standard(sequence, document_.classes(), wanted, folder, accept, source);
}

void LabelEditor::write_copy(const fs::path& folder) const {
    // Folders are replaced here: only ever one that is named in full and that holds an earlier copy (or nothing).
    if (!folder.is_absolute() || folder.filename().empty()) throw std::invalid_argument("a recovery copy needs a folder of its own, named in full");
    const auto ours = [](const fs::path& at) { return !fs::exists(at) || fs::is_empty(at) || fs::is_regular_file(at / "labels.yaml"); };
    const fs::path fresh = folder.string() + ".part";
    if (!ours(folder)) throw std::runtime_error(folder.string() + " holds something else; no recovery copy was written");
    fs::remove_all(fresh);
    fs::create_directories(fresh);
    for (const auto index : dirty_frames()) {
        const Frame& frame = const_cast<Document&>(document_).frame(index);
        const std::string name = std::to_string(index);
        // Counted as the file on disk has them: that is what will be opened again. Points that came back by undoing
        // past a save are not in it, so a copy cannot speak of them.
        std::vector<std::uint32_t> rows;
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (document_.sequence() || !document_.not_on_disk().size() || !document_.not_on_disk().test(p)) rows.push_back(static_cast<std::uint32_t>(p));
        if (frame.label_state != frame.saved_labels) {
            std::vector<std::uint16_t> cls(rows.size());
            std::vector<std::uint32_t> object(rows.size());
            for (std::size_t k = 0; k < rows.size(); ++k) cls[k] = frame.cls(rows[k]), object[k] = frame.object(rows[k]);
            io::write_label_file(fresh / (name + ".label"), cls, object);
        }
        if (frame.point_state != frame.saved_points) {
            std::vector<std::uint32_t> gone;
            for (std::size_t k = 0; k < rows.size(); ++k)
                if (frame.gone(rows[k])) gone.push_back(static_cast<std::uint32_t>(k));
            const std::size_t shape[1] = {gone.size()};
            io::write_replacing(fresh / (name + ".removed.npy"), [&](std::ostream& out) { io::write_npy(out, shape, io::Scalar::U4, gone.data()); });
        }
        if (frame.box_state != frame.saved_boxes) labels::save_boxes(fresh / (name + ".json"), frame.boxes, document_.classes(), document_.name(index));
    }
    document_.classes().save(fresh / "labels.yaml");
    fs::remove_all(folder);  // only now: a crash while writing leaves the older copy
    fs::rename(fresh, folder);
}

std::size_t LabelEditor::restore_copy(const fs::path& folder) {
    std::set<std::size_t> restored;
    Step step(*this);
    std::error_code ec;
    if (fs::is_regular_file(folder / "labels.yaml", ec)) edit_classes() = labels::ClassList::load(folder / "labels.yaml");
    for (std::size_t index = 0; index < document_.size(); ++index) {
        const fs::path labels_file = folder / (std::to_string(index) + ".label"), boxes_file = folder / (std::to_string(index) + ".json");
        if (fs::is_regular_file(labels_file, ec) && fs::file_size(labels_file) == 4 * document_.frame(index).size()) {
            const auto read = io::read_label_file(labels_file);
            std::vector<std::uint32_t> every(read.cls.size());
            std::iota(every.begin(), every.end(), 0u);
            if (write(index, every, [&](std::size_t p, std::uint32_t) { return read.cls[p] | (read.inst[p] << 16); }, false)) restored.insert(index);
        }
        if (fs::is_regular_file(boxes_file, ec)) edit_boxes(index) = labels::load_boxes(boxes_file), restored.insert(index);
        if (const fs::path gone_file = folder / (std::to_string(index) + ".removed.npy"); !document_.sequence() && fs::is_regular_file(gone_file, ec)) {
            const auto gone = io::read_npy(gone_file);
            FramePoints part{index, {}};
            for (std::size_t k = 0; k < gone.count(); ++k)
                if (gone.value(k) < static_cast<double>(document_.frame(index).size())) part.ids.push_back(static_cast<std::uint32_t>(gone.value(k)));
            if (remove({part})) restored.insert(index);
        }
    }
    return restored.size();
}

}  // namespace mapbarber::session
