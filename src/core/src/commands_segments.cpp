// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Labeling by pieces of objects instead of by a brush (session/commands.hpp): segments, choosing whole segments,
// streaks of points along the rays of a scanner, labels that keep off the objects they only touch, and the checks
// that find what bled over anyway.
#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "commands_detail.hpp"
#include "mapbarber/algo/clusters.hpp"
#include "mapbarber/algo/segments.hpp"
#include "mapbarber/labels/class_list.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/spatial/kdtree.hpp"

namespace mapbarber::session {

using json = nlohmann::ordered_json;
using namespace detail;

namespace {

constexpr std::size_t kSegmentLimit = 8'000'000;  // points segmented, or searched for streaks, in one call

Eigen::Vector3d point_of(const json& value) { return {value[0].get<double>(), value[1].get<double>(), value[2].get<double>()}; }

const json& need(const json& arguments, const char* name, const char* for_what) {
    if (!arguments.contains(name)) throw Refused{"invalid_argument", std::string("the argument '") + name + "' is missing (" + for_what + ")"};
    return arguments[name];
}

void add(Points& out, std::size_t frame, std::vector<std::uint32_t>&& ids) {
    if (!ids.empty()) out.push_back({frame, std::move(ids)});
}

std::vector<double> world_of(Document& document, const Points& points) {
    std::vector<double> out;
    out.reserve(3 * count(points));
    for (const auto& part : points) {
        const Frame& frame = document.frame(part.frame);
        for (const auto p : part.ids) {
            const Eigen::Vector3d at = frame.world(p);
            out.insert(out.end(), {at[0], at[1], at[2]});
        }
    }
    return out;
}

double two(double x) { return std::round(x * 100.0) / 100.0; }

// The part of the document a call works on: a box of the world, or all that is shown; never more than `most` points.
Points region(LabelEditor& editor, const json& arguments, std::size_t most, const char* what) {
    if (arguments.contains("low") != arguments.contains("high")) throw Refused{"invalid_argument", "a part of the world needs both 'low' and 'high'"};
    Points out;
    if (arguments.contains("low")) {
        const Eigen::Vector3d a = point_of(arguments["low"]), b = point_of(arguments["high"]);
        out = editor.inside(a.cwiseMin(b), a.cwiseMax(b));
    } else {
        out = editor.all();
    }
    const std::size_t total = count(out);
    if (!total) throw Refused{"invalid_argument", std::string("there are no points shown there (") + what + ")"};
    if (total > most)
        throw Refused{"too_large",
                      std::string("too many points for ") + what + ": " + std::to_string(total) + ", at most " + std::to_string(most) +
                          "; give a part of the world (low, high), or clip to it first",
                      {{"points", total}}};
    return out;
}

template <typename Count>
json top(const std::map<Count, std::size_t>& counts, const char* key, std::size_t most) {
    std::vector<std::pair<Count, std::size_t>> rows(counts.begin(), counts.end());
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    json out = json::array();
    for (std::size_t k = 0; k < std::min(rows.size(), most); ++k) out.push_back({{key, rows[k].first}, {"points", rows[k].second}});
    return out;
}

}  // namespace

// ---- segments

json Commands::segments(const json& arguments) {
    Document& document = need_document();
    const std::string action = arguments["action"].get<std::string>();
    json out = {{"action", action}};
    const auto settings_of = [&](const json& given, bool colours) {
        algo::SegmentSettings settings;
        settings.voxel = given.value("voxel", settings.voxel), settings.angle = given.value("angle", settings.angle);
        settings.colour = given.value("colour", colours ? 0.25 : 0.0), settings.scale = given.value("scale", settings.scale);
        settings.min_points = given.value("min_points", settings.min_points), settings.crease = given.value("crease", settings.crease);
        return settings;
    };
    const auto colours_of = [&](const Points& points) {
        std::vector<std::uint32_t> rgb;
        for (const auto& part : points)
            if (document.frame(part.frame).rgb.empty()) return std::vector<std::uint32_t>{};
        rgb.reserve(count(points));
        for (const auto& part : points) {
            const Frame& frame = document.frame(part.frame);
            for (const auto p : part.ids) rgb.push_back(frame.rgb[p]);
        }
        return rgb;
    };
    if (action == "make") {
        const Points points = region(*editor_, arguments, kSegmentLimit, "segments");
        const auto xyz = world_of(document, points);
        const auto rgb = colours_of(points);
        const auto settings = settings_of(arguments, !rgb.empty());
        std::vector<std::int64_t> number;
        try {
            number = algo::segments(xyz, rgb, settings);
        } catch (const std::invalid_argument& problem) {
            throw Refused{"invalid_argument", problem.what()};
        }
        auto made = std::make_unique<SegmentSet>();
        std::size_t k = 0;
        for (const auto& part : points) {
            auto& members = made->by_frame[part.frame];
            for (const auto p : part.ids) members.push_back({p, static_cast<std::uint32_t>(number[k++])});
            std::sort(members.begin(), members.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
        }
        made->count = number.empty() ? 0 : static_cast<std::uint32_t>(*std::max_element(number.begin(), number.end()) + 1);
        made->settings = {{"voxel", settings.voxel}, {"angle", settings.angle}, {"colour", settings.colour}, {"scale", settings.scale}, {"crease", settings.crease}, {"min_points", settings.min_points}};
        if (arguments.contains("low")) made->settings["low"] = arguments["low"], made->settings["high"] = arguments["high"];
        segments_ = std::move(made);
        out["segments"] = segments_->count, out["points"] = count(points), out["colours_used"] = settings.colour > 0 && !rgb.empty();
        out["settings"] = segments_->settings;
    } else if (action == "clear") {
        segments_.reset();
        out["done"] = true;
        return out;
    }
    if (!segments_) throw Refused{"invalid_argument", "there are no segments yet: make them first (action make, with low and high around what is to be labeled)"};
    SegmentSet& set = *segments_;
    if (action == "merge") {
        const auto wanted = need(arguments, "segments", "merge").get<std::vector<std::uint32_t>>();
        if (wanted.size() < 2) throw Refused{"invalid_argument", "merging needs two segments at least"};
        const std::set<std::uint32_t> others(wanted.begin() + 1, wanted.end());
        std::size_t moved = 0;
        for (auto& [_, members] : set.by_frame)
            for (auto& m : members)
                if (others.count(m.segment)) m.segment = wanted.front(), ++moved;
        out["segment"] = wanted.front(), out["points_moved"] = moved;
    } else if (action == "split" || action == "refine") {
        const auto number = need(arguments, "segment", action.c_str()).get<std::uint32_t>();
        Points points;
        for (const auto& [frame, members] : set.by_frame) {
            std::vector<std::uint32_t> ids;
            for (const auto& m : members)
                if (m.segment == number) ids.push_back(m.id);
            add(points, frame, std::move(ids));
        }
        if (points.empty()) throw Refused{"invalid_argument", "there is no segment of that number (or it has no points)"};
        const auto xyz = world_of(document, points);
        std::vector<std::int64_t> part(count(points), 0);
        if (action == "split") {  // by a plane across an axis: what lies above `at` becomes a segment of its own
            const std::string axis = need(arguments, "axis", "split").get<std::string>();
            const int a = axis == "x" ? 0 : axis == "y" ? 1 : 2;
            const double at = need(arguments, "at", "split").get<double>();
            for (std::size_t p = 0; p < part.size(); ++p) part[p] = xyz[3 * p + a] > at ? 1 : 0;
        } else {  // made again with settings of its own, finer as a rule
            const auto rgb = colours_of(points);
            part = algo::segments(xyz, rgb, settings_of(arguments, !rgb.empty()));
        }
        const std::int64_t parts = part.empty() ? 0 : *std::max_element(part.begin(), part.end()) + 1;
        std::size_t k = 0;
        std::vector<std::uint32_t> made;
        for (std::int64_t n = 1; n < parts; ++n) made.push_back(set.count + static_cast<std::uint32_t>(n - 1));
        for (const auto& piece : points) {
            auto& members = set.by_frame[piece.frame];
            for (const auto p : piece.ids) {
                const auto at = std::lower_bound(members.begin(), members.end(), p, [](const SegmentSet::Member& m, std::uint32_t v) { return m.id < v; });
                const auto which = part[k++];
                if (which > 0) at->segment = set.count + static_cast<std::uint32_t>(which - 1);
            }
        }
        set.count += static_cast<std::uint32_t>(std::max<std::int64_t>(parts - 1, 0));
        out["segment"] = number, out["new_segments"] = made;
    }
    // ---- the list: what each segment holds, the largest first
    const std::size_t n = set.count;
    std::vector<std::size_t> size(n, 0), unlabeled(n, 0);
    std::vector<Eigen::Vector3d> low(n, Eigen::Vector3d::Constant(INFINITY)), high(n, Eigen::Vector3d::Constant(-INFINITY)), sum(n, Eigen::Vector3d::Zero());
    std::vector<Eigen::Matrix3d> square(n, Eigen::Matrix3d::Zero());
    std::vector<std::map<std::uint16_t, std::size_t>> classes(n);
    std::vector<std::map<std::uint32_t, std::size_t>> objects(n);
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document.frame(index);
        for (const auto& m : members) {
            if (!editor_->visible(frame, m.id)) continue;
            const Eigen::Vector3d at = frame.world(m.id);
            const auto s = m.segment;
            ++size[s], low[s] = low[s].cwiseMin(at), high[s] = high[s].cwiseMax(at), sum[s] += at, square[s] += at * at.transpose();
            const auto cls = frame.cls(m.id);
            if (cls == labels::kUnlabeled) ++unlabeled[s];
            else ++classes[s][cls];
            if (const auto object = frame.object(m.id)) ++objects[s][object];
        }
    }
    const auto purity = [&](std::size_t s) {
        std::size_t labeled = 0, most = 0;
        for (const auto& [_, c] : classes[s]) labeled += c, most = std::max(most, c);
        return labeled ? static_cast<double>(most) / static_cast<double>(labeled) : 1.0;
    };
    std::optional<Eigen::Vector3d> near_point;
    if (arguments.contains("near")) near_point = point_of(arguments["near"]);
    const double reach = arguments.value("radius", 1.0);
    std::optional<std::pair<Eigen::Vector3d, Eigen::Vector3d>> box;
    if (action == "list" && arguments.contains("low") && arguments.contains("high")) {
        const Eigen::Vector3d a = point_of(arguments["low"]), b = point_of(arguments["high"]);
        box = std::pair(a.cwiseMin(b), a.cwiseMax(b));
    }
    const std::optional<std::uint16_t> of_class = arguments.contains("class") ? std::optional(arguments["class"].get<std::uint16_t>()) : std::nullopt;
    const bool only_unlabeled = arguments.value("unlabeled", false), only_mixed = arguments.value("mixed", false);
    std::vector<std::uint32_t> wanted;
    for (std::uint32_t s = 0; s < n; ++s) {
        if (!size[s]) continue;
        if (near_point && ((near_point->cwiseMax(low[s]).cwiseMin(high[s])) - *near_point).norm() > reach) continue;
        if (box && ((high[s].array() < box->first.array()).any() || (low[s].array() > box->second.array()).any())) continue;
        if (of_class && !classes[s].count(*of_class)) continue;
        if (only_unlabeled && !unlabeled[s]) continue;
        if (only_mixed && purity(s) >= 0.95) continue;
        wanted.push_back(s);
    }
    std::sort(wanted.begin(), wanted.end(), [&](auto a, auto b) { return size[a] != size[b] ? size[a] > size[b] : a < b; });
    const Page some = page(arguments, wanted.size(), action == "list" ? limits_.list : std::min<std::size_t>(limits_.list, 20));
    json items = json::array();
    for (std::size_t k = some.from; k < some.from + some.count; ++k) {
        const auto s = wanted[k];
        const Eigen::Vector3d mean = sum[s] / static_cast<double>(size[s]);
        const Eigen::Matrix3d spread = square[s] / static_cast<double>(size[s]) - mean * mean.transpose();
        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(spread);
        const Eigen::Vector3d value = solver.eigenvalues().cwiseMax(0.0).cwiseSqrt();
        json shape = {{"linear", 1.0}, {"planar", 0.0}, {"scatter", 0.0}};
        if (value[2] > 0) shape = {{"linear", two((value[2] - value[1]) / value[2])}, {"planar", two((value[1] - value[0]) / value[2])}, {"scatter", two(value[0] / value[2])}};
        json item = {{"segment", s}, {"points", size[s]}, {"unlabeled", unlabeled[s]}, {"centre", triple(mean)}, {"low", triple(low[s])}, {"high", triple(high[s])}, {"shape", shape}};
        if (!classes[s].empty()) item["classes"] = top(classes[s], "class", 3), item["purity"] = two(purity(s));
        if (!objects[s].empty()) item["objects"] = top(objects[s], "object", 3);
        items.push_back(std::move(item));
    }
    out["list"] = listed(some, std::move(items));
    return out;
}

Points Commands::segment_points(const json& arguments) {
    if (!segments_) throw Refused{"invalid_argument", "there are no segments yet: make them first with the tool `segments`"};
    const auto wanted = need(arguments, "segments", "segment").get<std::set<std::uint32_t>>();
    Points out;
    for (const auto& [index, members] : segments_->by_frame) {
        const Frame& frame = document_->frame(index);
        std::vector<std::uint32_t> ids;
        for (const auto& m : members)
            if (wanted.count(m.segment) && editor_->visible(frame, m.id)) ids.push_back(m.id);
        add(out, index, std::move(ids));
    }
    return out;
}

// Whole segments for what was found: a segment comes in whole when at least `share` of its points were found, and
// stays out else. What lies in no segment stays out too.
Points Commands::snapped(const Points& found, double share, json& out) const {
    if (!segments_) throw Refused{"invalid_argument", "`snap` takes whole segments: make them first with the tool `segments`"};
    const SegmentSet& set = *segments_;
    std::vector<std::size_t> hit(set.count, 0), size(set.count, 0);
    std::size_t outside = 0;
    for (const auto& part : found)
        for (const auto p : part.ids) {
            if (const auto s = set.of(part.frame, p)) ++hit[*s];
            else ++outside;
        }
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        for (const auto& m : members)
            if (editor_->visible(frame, m.id)) ++size[m.segment];
    }
    std::vector<bool> taken(set.count, false);
    std::size_t whole = 0, left = 0;
    for (std::size_t s = 0; s < set.count; ++s) {
        if (!hit[s]) continue;
        taken[s] = static_cast<double>(hit[s]) >= share * static_cast<double>(size[s]);
        taken[s] ? ++whole : ++left;
    }
    Points result;
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        std::vector<std::uint32_t> ids;
        for (const auto& m : members)
            if (taken[m.segment] && editor_->visible(frame, m.id)) ids.push_back(m.id);
        add(result, index, std::move(ids));
    }
    out["snap"] = {{"share", share}, {"segments_taken", whole}, {"segments_left_out", left}, {"points_found", count(found)}, {"points_taken", count(result)},
                   {"outside_segments", outside}};
    return result;
}

// Points strung out along the rays from where the scanner stood: what a scanner makes at the edge of an object, where
// a ray partly hits it and partly what lies behind. Their neighbourhood is a line, and the line points to the scanner.
Points Commands::streaks(const json& arguments) {
    Document& document = need_document();
    Eigen::Vector3d origin;
    if (arguments.contains("origin")) {
        origin = point_of(arguments["origin"]);
    } else if (photos_ && photos_->size()) {
        origin.setZero();
        for (const auto& pose : photos_->color_poses) origin += pose.block<3, 1>(0, 3);
        origin /= static_cast<double>(photos_->size());
    } else {
        throw Refused{"invalid_argument", "streaks point to where the scanner stood: give 'origin' (or open the photos of the scan: their cameras are taken)"};
    }
    const Points points = region(*editor_, arguments, kSegmentLimit, "streaks");
    const auto xyz = world_of(document, points);
    const std::size_t n = algo::count(xyz);
    const std::size_t k = std::min<std::size_t>(arguments.value("neighbours", std::size_t{16}), n);
    const double linearity = arguments.value("linearity", 0.8), cosine = std::cos(arguments.value("angle", 20.0) * M_PI / 180.0);
    if (k < 4) return {};
    const spatial::KdTree tree(xyz);
    std::vector<char> streak(n, 0);
    const auto total = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel for schedule(dynamic, 4096)
    for (std::ptrdiff_t i = 0; i < total; ++i) {
        const auto p = static_cast<std::size_t>(i);
        std::vector<std::uint32_t> index(k);
        std::vector<double> distance(k);
        const std::size_t found = tree.nearest(&xyz[3 * p], k, index.data(), distance.data());
        if (found < 4) continue;
        Eigen::Vector3d mean = Eigen::Vector3d::Zero();
        for (std::size_t j = 0; j < found; ++j) mean += Eigen::Vector3d(xyz[3 * index[j]], xyz[3 * index[j] + 1], xyz[3 * index[j] + 2]);
        mean /= static_cast<double>(found);
        Eigen::Matrix3d spread = Eigen::Matrix3d::Zero();
        for (std::size_t j = 0; j < found; ++j) {
            const Eigen::Vector3d d = Eigen::Vector3d(xyz[3 * index[j]], xyz[3 * index[j] + 1], xyz[3 * index[j] + 2]) - mean;
            spread += d * d.transpose();
        }
        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(spread);
        const Eigen::Vector3d value = solver.eigenvalues().cwiseMax(0.0).cwiseSqrt();
        if (value[2] <= 0 || (value[2] - value[1]) / value[2] < linearity) continue;
        const Eigen::Vector3d ray = (Eigen::Vector3d(xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]) - origin).normalized();
        if (std::abs(solver.eigenvectors().col(2).dot(ray)) >= cosine) streak[p] = 1;
    }
    Points out;
    std::size_t at = 0;
    for (const auto& part : points) {
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids)
            if (streak[at++]) ids.push_back(p);
        add(out, part.frame, std::move(ids));
    }
    return out;
}

// ---- what bled over: checks

Points Commands::mixed_objects() const {  // points of an object whose class is not the one most of the object has
    std::map<std::uint32_t, std::map<std::uint16_t, std::size_t>> tally;
    for (const auto index : editor_->shown()) {
        const Frame& frame = document_->frame(index);
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (const auto object = frame.object(p); object && editor_->visible(frame, p)) ++tally[object][frame.cls(p)];
    }
    std::map<std::uint32_t, std::uint16_t> main;
    for (const auto& [object, classes] : tally)
        if (classes.size() > 1)
            main[object] = std::max_element(classes.begin(), classes.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    Points out;
    if (main.empty()) return out;
    for (const auto index : editor_->shown()) {
        const Frame& frame = document_->frame(index);
        std::vector<std::uint32_t> ids;
        for (std::size_t p = 0; p < frame.size(); ++p) {
            const auto object = frame.object(p);
            if (!object || !editor_->visible(frame, p)) continue;
            if (const auto found = main.find(object); found != main.end() && frame.cls(p) != found->second) ids.push_back(static_cast<std::uint32_t>(p));
        }
        add(out, index, std::move(ids));
    }
    return out;
}

Points Commands::mixed_segments() const {  // labeled points of a segment whose class is not the one most of it has
    if (!segments_) throw Refused{"invalid_argument", "mixed_segments needs segments: make them first with the tool `segments`"};
    const SegmentSet& set = *segments_;
    std::vector<std::map<std::uint16_t, std::size_t>> tally(set.count);
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        for (const auto& m : members)
            if (const auto cls = frame.cls(m.id); cls && editor_->visible(frame, m.id)) ++tally[m.segment][cls];
    }
    std::vector<std::uint16_t> main(set.count, 0);
    for (std::size_t s = 0; s < set.count; ++s)
        if (tally[s].size() > 1)
            main[s] = std::max_element(tally[s].begin(), tally[s].end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    Points out;
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        std::vector<std::uint32_t> ids;
        for (const auto& m : members) {
            const auto cls = frame.cls(m.id);
            if (main[m.segment] && cls && cls != main[m.segment] && editor_->visible(frame, m.id)) ids.push_back(m.id);
        }
        add(out, index, std::move(ids));
    }
    return out;
}

Points Commands::split_objects(double gap) const {  // every piece of an object but its largest
    std::map<std::uint32_t, Points> objects;
    for (const auto index : editor_->shown()) {
        const Frame& frame = document_->frame(index);
        std::map<std::uint32_t, std::vector<std::uint32_t>> here;
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (const auto object = frame.object(p); object && editor_->visible(frame, p) && frame.local(p).allFinite()) here[object].push_back(static_cast<std::uint32_t>(p));
        for (auto& [object, ids] : here) objects[object].push_back({index, std::move(ids)});
    }
    std::map<std::size_t, std::vector<std::uint32_t>> found;
    for (const auto& [_, points] : objects) {
        const auto group = algo::components(world_of(*document_, points), gap);
        if (group.empty()) continue;
        std::vector<std::size_t> sizes(static_cast<std::size_t>(*std::max_element(group.begin(), group.end())) + 1, 0);
        if (sizes.size() < 2) continue;
        for (const auto g : group) ++sizes[static_cast<std::size_t>(g)];
        const auto largest = std::max_element(sizes.begin(), sizes.end()) - sizes.begin();
        std::size_t k = 0;
        for (const auto& part : points)
            for (const auto p : part.ids)
                if (group[k++] != largest) found[part.frame].push_back(p);
    }
    Points out;
    for (auto& [frame, ids] : found) {
        std::sort(ids.begin(), ids.end());
        add(out, frame, std::move(ids));
    }
    return out;
}

// Unlabeled points of a segment take the class most of its labeled points have, as suggestions, when enough of it is
// labeled (`share`) and that class has most of it (`purity`). Nothing goes from one segment to the next.
std::size_t Commands::fill_segments(double purity, double share) {
    if (!segments_) throw Refused{"invalid_argument", "filling within segments needs segments: make them first with the tool `segments`"};
    const SegmentSet& set = *segments_;
    std::vector<std::map<std::uint16_t, std::size_t>> tally(set.count);
    std::vector<std::size_t> size(set.count, 0);
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        for (const auto& m : members) {
            if (!editor_->visible(frame, m.id)) continue;
            ++size[m.segment];
            if (const auto cls = frame.cls(m.id); cls && !frame.suggested(m.id)) ++tally[m.segment][cls];  // labels only: suggestions do not breed
        }
    }
    std::vector<std::uint16_t> fill(set.count, 0);
    for (std::size_t s = 0; s < set.count; ++s) {
        std::size_t labeled = 0, most = 0;
        std::uint16_t best = 0;
        for (const auto& [cls, c] : tally[s]) {
            labeled += c;
            if (c > most) most = c, best = cls;
        }
        if (labeled && static_cast<double>(labeled) >= share * static_cast<double>(size[s]) && static_cast<double>(most) >= purity * static_cast<double>(labeled)) fill[s] = best;
    }
    std::map<std::uint16_t, Points> by_class;
    for (const auto& [index, members] : set.by_frame) {
        const Frame& frame = document_->frame(index);
        std::map<std::uint16_t, std::vector<std::uint32_t>> here;
        for (const auto& m : members)
            if (fill[m.segment] && frame.cls(m.id) == labels::kUnlabeled && editor_->visible(frame, m.id)) here[fill[m.segment]].push_back(m.id);
        for (auto& [cls, ids] : here) by_class[cls].push_back({index, std::move(ids)});
    }
    const Rule kept = std::exchange(editor_->rule, Rule::Unlabeled);
    std::size_t changed = 0;
    try {
        LabelEditor::Step step(*editor_);
        for (const auto& [cls, points] : by_class) changed += editor_->assign(editor_->writable(points), cls, std::nullopt, true);
    } catch (...) {
        editor_->rule = kept;
        throw;
    }
    editor_->rule = kept;
    return changed;
}

// ---- labels that keep off other objects

Points Commands::guarded(const Points& points, std::uint16_t number, const json& arguments, json& out) const {
    const bool own = arguments.value("own_object", false);
    const std::optional<std::uint32_t> join = arguments.contains("object") ? std::optional(arguments["object"].get<std::uint32_t>()) : std::nullopt;
    const bool objects_change = own || join || number == labels::kUnlabeled;
    std::set<std::uint32_t> let;
    if (arguments.contains("replace_objects")) let = arguments["replace_objects"].get<std::set<std::uint32_t>>();
    const bool any = arguments.value("any_object", false);
    // what would change, and whose
    std::map<std::uint16_t, std::size_t> from;
    std::map<std::uint32_t, std::size_t> touched;
    for (const auto& part : points) {
        const Frame& frame = document_->frame(part.frame);
        for (const auto p : part.ids) {
            const auto cls = frame.cls(p);
            const auto object = frame.object(p);
            const bool changes = cls != number || objects_change || frame.suggested(p);
            if (!changes) continue;
            ++from[cls];
            if (object && (!join || object != *join)) ++touched[object];
        }
    }
    std::set<std::uint32_t> held;
    json objects = json::array();
    if (!touched.empty()) {
        std::map<std::uint32_t, std::size_t> whole;  // points of each touched object shown
        for (const auto index : editor_->shown()) {
            const Frame& frame = document_->frame(index);
            for (std::size_t p = 0; p < frame.size(); ++p)
                if (const auto object = frame.object(p); object && touched.count(object) && editor_->visible(frame, p)) ++whole[object];
        }
        for (const auto& [object, n] : touched) {
            // most of it: the object itself is being relabeled; less: a label running over from what touches it
            const bool most = 2 * n > whole[object];
            const bool kept = !most && !any && !let.count(object);
            if (kept) held.insert(object);
            if (objects.size() < limits_.list) objects.push_back({{"object", object}, {"points", n}, {"of", whole[object]}, {"held_back", kept}});
        }
    }
    out["from_classes"] = top(from, "class", 8);
    if (!objects.empty()) out["objects_touched"] = std::move(objects);
    if (held.empty()) return points;
    Points result;
    std::size_t kept = 0;
    for (const auto& part : points) {
        const Frame& frame = document_->frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids) {
            if (held.count(frame.object(p))) {
                ++kept;
                continue;
            }
            ids.push_back(p);
        }
        add(result, part.frame, std::move(ids));
    }
    out["held_back_by_objects"] = kept;
    out["hint"] = "points of other objects that this covers less than half of kept their labels: to cut into an object on purpose, give its number in "
                  "replace_objects; to relabel a whole object, choose all of it (select by object) or use objects set_class";
    return result;
}

}  // namespace mapbarber::session
