// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/labels/auto_boxes.hpp"

#include <unordered_map>
#include <Eigen/Dense>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "mapbarber/labels/boxes.hpp"

namespace mapbarber::labels {

namespace {
constexpr double kPi = 3.14159265358979323846;

algo::UprightBox shape_of(const Box& box) { return {box.center, box.size, box.yaw}; }

double round3(double value) {  // Python's round(value, 3)
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", value);
    return std::strtod(text, nullptr);
}

double wrapped(double angle) {  // (angle + pi) % (2 pi) - pi
    double turned = std::fmod(angle + kPi, 2 * kPi);
    if (turned < 0) turned += 2 * kPi;
    return turned - kPi;
}

bool by_hand(const Box& box) { return box.extra.value("key", false); }

std::vector<Box>::iterator of_object(std::vector<Box>& boxes, std::uint32_t number) {
    return std::find_if(boxes.begin(), boxes.end(), [&](const Box& box) { return box.instance == number; });
}

// Turn a box to the heading tracking chose, by quarter turns, without changing the space it covers.
void face_like(Box& box, double world_yaw, double oriented_yaw) {
    const auto quarter = static_cast<long>(std::nearbyint(wrapped(oriented_yaw - world_yaw) / (kPi / 2)));
    if (quarter % 2) std::swap(box.size[0], box.size[1]);
    box.yaw = wrapped(box.yaw + static_cast<double>(quarter) * kPi / 2);
}
}  // namespace

void AutoBoxes::set(const AutoBoxSettings& settings) {
    const auto& a = settings.ground;
    const auto& b = settings_.ground;
    if (a.cell != b.cell || a.slope != b.slope || a.tolerance != b.tolerance || a.low_share != b.low_share) above_.clear();
    settings_ = settings;
}

void AutoBoxes::trim() {
    const auto& shown = editor_.shown();
    std::erase_if(above_, [&](const auto& item) { return !std::binary_search(shown.begin(), shown.end(), item.first); });
}

bool AutoBoxes::soft(std::uint16_t cls) const {
    const ClassInfo* info = editor_.document().classes().find(cls);
    return info && info->soft;
}

algo::FollowSettings AutoBoxes::follow() const {
    algo::FollowSettings out;
    out.reach = settings_.reach, out.gap = settings_.gap, out.trust = settings_.accept;
    out.least = std::max<std::size_t>(3, settings_.min_points / 4);
    return out;
}

const memory::Buffer<std::uint32_t>& AutoBoxes::above_ground(std::size_t index) {
    if (const auto found = above_.find(index); found != above_.end()) return found->second;
    const session::Frame& frame = at(index);
    auto xyz = memory::Buffer<double>::uninitialized(3 * frame.size(), memory::Category::Scratch);
    for (std::size_t p = 0; p < frame.size(); ++p) {
        const Eigen::Vector3d local = frame.local(p);
        for (std::size_t a = 0; a < 3; ++a) xyz[3 * p + a] = local[static_cast<int>(a)];
    }
    const auto height = algo::height_above_ground(xyz.span(), settings_.ground);
    auto stands = [&](double h) { return std::isfinite(h) && h > settings_.ground.tolerance; };
    auto ids = memory::Buffer<std::uint32_t>::uninitialized(static_cast<std::size_t>(std::count_if(height.begin(), height.end(), stands)),
                                                            memory::Category::Index);
    std::size_t kept = 0;
    for (std::size_t p = 0; p < height.size(); ++p)
        if (stands(height[p])) ids[kept++] = static_cast<std::uint32_t>(p);
    return above_.insert_or_assign(index, std::move(ids)).first->second;
}

template <typename Wanted>
algo::NearPoints AutoBoxes::points_in(std::size_t index, const algo::UprightBox& box, Wanted wanted) {
    const algo::InBox within(box);
    const session::Frame& frame = at(index);
    algo::NearPoints out;
    for (const auto p : above_ground(index).span()) {
        const Eigen::Vector3d world = frame.world(p);
        if (!within(world[0], world[1], world[2]) || !wanted(p)) continue;
        out.ids.push_back(p);
        out.xyz.insert(out.xyz.end(), {world[0], world[1], world[2]});
    }
    return out;
}

// What may belong to an object: points above the ground that are unlabeled, only suggested, or its own already.
algo::Scene AutoBoxes::scene_of(std::size_t index, std::uint32_t number) {
    return [this, index, number](const algo::UprightBox& search) {
        const session::Frame& frame = at(index);
        return points_in(index, search, [&](std::uint32_t p) { return frame.cls(p) == kUnlabeled || frame.suggested(p) || frame.object(p) == number; });
    };
}

// Points that stand around a box without belonging to its object: not taken later either.
std::vector<double> AutoBoxes::aside(std::size_t index, const algo::UprightBox& world, const algo::Indices& members, double reach) {
    algo::UprightBox around = world;
    for (auto& v : around.size) v += 2 * reach;
    return points_in(index, around, [&](std::uint32_t p) { return !std::binary_search(members.begin(), members.end(), static_cast<std::int64_t>(p)); }).xyz;
}

// The labels and the box a track found in a frame; points that are the object's for certain already stay so.
void AutoBoxes::store(std::size_t index, const algo::Track& track, std::uint16_t cls, std::uint32_t number, bool sure) {
    const auto& found = track.results().at(static_cast<int>(index));
    const session::Frame& frame = at(index);
    std::vector<std::uint32_t> fresh;
    for (const auto id : found.ids) {
        const auto p = static_cast<std::size_t>(id);
        if (frame.cls(p) != cls || frame.object(p) != number || frame.suggested(p)) fresh.push_back(static_cast<std::uint32_t>(p));
    }
    editor_.assign({{index, std::move(fresh)}}, cls, number, !sure);
    const auto world = track.box_in(static_cast<int>(index));
    Box box;
    box.cls = cls, box.instance = number, box.center = world.center, box.size = world.size, box.yaw = world.yaw;
    box = moved(std::move(box), frame.pose.inverse());
    box.extra["points"] = found.ids.size(), box.extra["score"] = round3(found.score), box.extra["left"] = found.left;
    auto& boxes = editor_.edit_boxes(index);
    std::erase_if(boxes, [&](const Box& other) { return other.instance == number; });
    boxes.push_back(std::move(box));
}

AutoBoxSummary AutoBoxes::track(int direction, const Progress& progress) {
    AutoBoxSummary out;
    const auto* sequence = editor_.document().sequence();
    if (!sequence || !sequence->poses() || editor_.shown().size() < 2) return out;
    std::vector<int> order(editor_.shown().begin(), editor_.shown().end());
    if (direction < 0) std::reverse(order.begin(), order.end());
    const auto boxes = [&](int frame) -> std::vector<Box>& { return at(static_cast<std::size_t>(frame)).boxes; };
    std::vector<std::pair<int, std::uint32_t>> starts;
    for (const int frame : order)
        for (const auto& box : boxes(frame))
            if (box.instance && by_hand(box)) starts.emplace_back(frame, box.instance);
    if (starts.empty())
        for (const int frame : order) {
            for (const auto& box : boxes(frame))
                if (box.instance) starts.emplace_back(frame, box.instance);
            if (!starts.empty()) break;
        }
    if (starts.empty()) return out;
    out.started = true;
    const std::set<std::pair<int, std::uint32_t>> keyed(starts.begin(), starts.end());
    struct Plan { std::uint32_t number; std::vector<int> path; };
    std::vector<Plan> plans;
    std::size_t total = 0, done = 0;
    for (const auto& [frame, number] : starts) {
        const auto from = std::find(order.begin(), order.end(), frame);
        const auto ahead = std::find_if(from + 1, order.end(), [&, n = number](int other) { return keyed.count({other, n}) > 0; });
        if (ahead - from > 1) plans.push_back({number, {from, ahead}}), total += static_cast<std::size_t>(ahead - from) - 1;
    }
    const session::LabelEditor::Step step(editor_);
    for (const auto& [number, path] : plans) {
        const std::size_t end = done + path.size() - 1, start = static_cast<std::size_t>(path.front());
        const session::Frame& origin = at(start);
        const Box first = *of_object(boxes(path.front()), number);
        algo::Indices members;
        std::vector<double> points;
        for (std::size_t p = 0; p < origin.labels.size(); ++p) {
            if (origin.object(p) != number || origin.cls(p) != first.cls) continue;
            const Eigen::Vector3d world = origin.world(p);
            members.push_back(static_cast<std::int64_t>(p)), points.insert(points.end(), {world[0], world[1], world[2]});
        }
        if (members.size() >= 3) {
            const algo::UprightBox world = shape_of(moved(first, origin.pose));
            algo::TrackOptions options;
            options.rigid = !soft(first.cls), options.margin = settings_.gap / 2.0, options.gap = settings_.gap;
            algo::Track track(world, points, options, aside(start, world, members, settings_.reach + settings_.gap));
            track.run(path, path.front(), [&, n = number](int frame) { return scene_of(static_cast<std::size_t>(frame), n); }, follow(), {1},
                      [&] { if (progress) progress(++done, total); });
            for (const auto& [frame, found] : track.results()) {
                const bool sure = found.score >= settings_.accept;
                store(static_cast<std::size_t>(frame), track, first.cls, number, sure);
                ++out.followed, out.unsure += static_cast<std::size_t>(!sure);
            }
            if (!track.results().empty()) face_like(*of_object(editor_.edit_boxes(start), number), world.yaw, track.box_in(path.front()).yaw);
            out.lost += static_cast<std::size_t>(track.results().size() < path.size() - 1);
        }
        done = end;
    }
    return out;
}

AutoBoxSummary AutoBoxes::again(std::size_t key, std::size_t index, const Progress& progress) {
    AutoBoxSummary out;
    const auto* sequence = editor_.document().sequence();
    const session::Frame& origin = at(key);
    if (!sequence || !sequence->poses() || index >= origin.boxes.size() || !origin.boxes[index].instance) return out;
    const std::uint16_t cls = origin.boxes[index].cls;
    const std::uint32_t number = origin.boxes[index].instance;
    const algo::UprightBox world = shape_of(moved(origin.boxes[index], origin.pose));
    // up to the nearest box of the same object made or corrected by hand on either side
    int before = -1, after = static_cast<int>(sequence->size());
    const int own = static_cast<int>(key);
    std::vector<int> segment;
    for (const auto shown : editor_.shown()) {
        const auto& boxes = at(shown).boxes;
        if (shown == key || std::none_of(boxes.begin(), boxes.end(), [&](const Box& b) { return by_hand(b) && b.instance == number; })) continue;
        if (shown < key) before = std::max(before, static_cast<int>(shown));
        else after = std::min(after, static_cast<int>(shown));
    }
    for (const auto shown : editor_.shown())
        if (before < static_cast<int>(shown) && static_cast<int>(shown) < after) segment.push_back(static_cast<int>(shown));
    algo::UprightBox held = world;
    for (auto& v : held.size) v += 0.05;
    const auto members = scene_of(key, number)(held);  // in its own frame the box decides which points are the object
    if (members.ids.size() < 3) return out;
    out.started = true, out.first = segment.front(), out.last = segment.back();

    algo::TrackOptions options;
    options.rigid = !soft(cls), options.margin = settings_.gap / 2.0, options.gap = settings_.gap, options.fixed = true;
    algo::Track track(world, members.xyz, options, aside(key, world, members.ids, settings_.reach + settings_.gap));
    std::size_t done = 0;
    track.run(segment, own, [&](int frame) { return scene_of(static_cast<std::size_t>(frame), number); }, follow(), {1, -1},
              [&] { if (progress) progress(++done, segment.size() - 1); });
    const session::LabelEditor::Step step(editor_);
    const auto release = [&](std::size_t shown, const algo::Indices& ids) {  // a wrong track's points
        const session::Frame& frame = at(shown);
        std::vector<std::uint32_t> old;
        for (std::size_t p = 0; p < frame.labels.size(); ++p)
            if (frame.object(p) == number && !frame.gone(p) && !std::binary_search(ids.begin(), ids.end(), static_cast<std::int64_t>(p))) old.push_back(static_cast<std::uint32_t>(p));
        out.released += editor_.assign({{shown, std::move(old)}}, kUnlabeled, 0u);
    };
    for (const auto& [frame, found] : track.results()) {
        const bool sure = found.score >= settings_.accept;
        release(static_cast<std::size_t>(frame), found.ids);
        store(static_cast<std::size_t>(frame), track, cls, number, sure);
        ++out.followed, out.unsure += static_cast<std::size_t>(!sure);
    }
    release(key, members.ids);
    editor_.assign({{key, {members.ids.begin(), members.ids.end()}}}, cls, number);
    editor_.edit_boxes(key)[index].extra["key"] = true;
    return out;
}

std::map<std::pair<std::size_t, std::size_t>, std::vector<std::uint32_t>> AutoBoxes::strays() const {
    std::map<std::pair<std::size_t, std::size_t>, std::vector<std::uint32_t>> out;
    for (const auto index : editor_.shown()) {
        const session::Frame& frame = editor_.document().frame(index);
        struct Boxed {
            std::size_t box;
            algo::InBox within;
            std::vector<std::uint32_t> ids;
        };
        std::unordered_map<std::uint32_t, std::vector<Boxed>> boxed;  // by the label word of the object's points
        for (std::size_t b = 0; b < frame.boxes.size(); ++b) {
            const Box& box = frame.boxes[b];
            if (!box.instance) continue;
            algo::UprightBox wide = shape_of(box);
            for (auto& v : wide.size) v += settings_.gap;
            boxed[box.cls | (box.instance << 16)].push_back({b, algo::InBox(wide), {}});
        }
        if (boxed.empty()) continue;
        std::uint32_t last = 0;
        std::vector<Boxed>* mine = nullptr;  // neighbours mostly share a label: looked up only when it changes
        for (std::size_t p = 0; p < frame.labels.size(); ++p) {
            if (const auto word = frame.labels[p]; word != last) {
                const auto found = boxed.find(word);
                last = word, mine = found == boxed.end() ? nullptr : &found->second;
            }
            if (!mine || frame.gone(p)) continue;
            const Eigen::Vector3d at = frame.local(p);
            for (auto& one : *mine)
                if (!one.within(at[0], at[1], at[2])) one.ids.push_back(static_cast<std::uint32_t>(p));
        }
        for (auto& [_, several] : boxed)
            for (auto& one : several)
                if (!one.ids.empty()) out[{index, one.box}] = std::move(one.ids);
    }
    return out;
}

std::vector<std::uint32_t> AutoBoxes::left_beside(std::size_t index, const Box& box) {
    const session::Frame& frame = at(index);
    algo::Indices owned, free;
    std::vector<double> xyz;  // of both, the object's own points first
    std::vector<std::uint32_t> ids;
    const auto take = [&](std::size_t p, algo::Indices& into) {
        const Eigen::Vector3d world = frame.world(p);
        into.push_back(static_cast<std::int64_t>(ids.size())), ids.push_back(static_cast<std::uint32_t>(p)), xyz.insert(xyz.end(), {world[0], world[1], world[2]});
    };
    if (!box.instance) return {};
    for (std::size_t p = 0; p < frame.labels.size(); ++p)
        if (frame.object(p) == box.instance && !frame.gone(p)) take(p, owned);
    if (owned.empty()) return {};
    algo::UprightBox wide = shape_of(moved(box, frame.pose));
    for (auto& v : wide.size) v += 4 * settings_.gap;
    const algo::InBox within(wide);
    const auto look = [&](std::size_t p) {
        if (frame.cls(p) != kUnlabeled || frame.gone(p)) return;
        const Eigen::Vector3d world = frame.world(p);
        if (within(world[0], world[1], world[2])) take(p, free);
    };
    if (editor_.document().sequence()) {
        for (const auto p : above_ground(index).span()) look(p);
    } else {  // a single cloud may be anything, not a scan with ground around a sensor
        for (std::size_t p = 0; p < frame.size(); ++p) look(p);
    }
    if (free.empty()) return {};
    const std::size_t own = owned.size();
    std::vector<std::uint32_t> out;
    for (const auto k : algo::with_feet(xyz, std::move(owned), std::move(free), settings_.gap))
        if (static_cast<std::size_t>(k) >= own) out.push_back(ids[static_cast<std::size_t>(k)]);
    std::sort(out.begin(), out.end());
    return out;
}

session::Points AutoBoxes::leftovers(const Progress& progress) {
    session::Points out;
    const auto& shown = editor_.shown();
    for (std::size_t done = 0; done < shown.size(); ++done) {
        if (progress) progress(done, shown.size());
        std::set<std::uint32_t> ids;
        for (const auto& box : at(shown[done]).boxes)
            for (const auto p : left_beside(shown[done], box)) ids.insert(p);
        if (!ids.empty()) out.push_back({shown[done], {ids.begin(), ids.end()}});
    }
    return out;
}

std::size_t AutoBoxes::take_leftovers(const Progress& progress) {
    const session::LabelEditor::Step step(editor_);
    std::size_t taken = 0;
    const auto& shown = editor_.shown();
    for (std::size_t done = 0; done < shown.size(); ++done) {
        if (progress) progress(done, shown.size());
        const std::size_t index = shown[done];
        std::map<std::uint32_t, std::array<std::array<double, 3>, 2>> growth;  // by object: how far each side moves out
        const auto boxes = at(index).boxes;                                     // as they were before
        for (const auto& box : boxes) {
            const auto ids = left_beside(index, box);
            if (ids.empty()) continue;
            taken += editor_.assign({{index, ids}}, box.cls, box.instance);
            auto& [low, high] = growth.try_emplace(box.instance, std::array<std::array<double, 3>, 2>{}).first->second;
            const double c = std::cos(box.yaw), s = std::sin(box.yaw);
            for (const auto p : ids) {
                const Eigen::Vector3d at_point = at(index).local(p);
                const double x = at_point[0] - box.center[0], y = at_point[1] - box.center[1];
                const double local[3] = {c * x + s * y, -s * x + c * y, at_point[2] - box.center[2]};
                for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], local[a] + box.size[a] / 2), high[a] = std::max(high[a], local[a] - box.size[a] / 2);
            }
        }
        if (growth.empty()) continue;
        for (auto& box : editor_.edit_boxes(index)) {
            const auto found = growth.find(box.instance);
            if (found == growth.end()) continue;
            const auto& [low, high] = found->second;
            const double c = std::cos(box.yaw), s = std::sin(box.yaw);
            const double middle[3] = {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2};
            box.center[0] += c * middle[0] - s * middle[1], box.center[1] += s * middle[0] + c * middle[1], box.center[2] += middle[2];
            for (std::size_t a = 0; a < 3; ++a) box.size[a] += high[a] - low[a];
            box.extra["left"] = 0;
        }
    }
    return taken;
}

}  // namespace mapbarber::labels
