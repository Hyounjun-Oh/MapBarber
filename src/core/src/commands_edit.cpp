// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The commands that change a document in memory, and the two that write files (session/commands.hpp).
#include <Eigen/Geometry>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>

#include "commands_detail.hpp"
#include "mapbarber/algo/clusters.hpp"
#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/md5.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/document.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;
using namespace detail;

namespace {

Eigen::Vector3d point_of(const json& value) { return {value[0].get<double>(), value[1].get<double>(), value[2].get<double>()}; }

const json& need(const json& arguments, const char* name, const char* for_what) {
    if (!arguments.contains(name)) throw Refused{"invalid_argument", std::string("the argument '") + name + "' is missing (" + for_what + ")"};
    return arguments[name];
}

bool below(const fs::path& root, const fs::path& path) {  // by whole names
    auto r = root.begin(), p = path.begin();
    for (; r != root.end(); ++r, ++p) {
        if (r->empty()) continue;
        if (p == path.end() || *p != *r) return false;
    }
    return true;
}

BoxOptions box_options(const json& arguments) {
    BoxOptions options;
    options.gap = arguments.value("gap", options.gap), options.min_points = arguments.value("min_points", options.min_points);
    return options;
}

}  // namespace

// ---- whose document

void Commands::close() noexcept {
    if (attached_) return;
    own_boxes_.reset(), own_editor_.reset(), own_document_.reset(), segments_.reset();
    document_ = nullptr, editor_ = nullptr, boxes_ = nullptr;
    opened_.clear(), journal_.clear(), journal_saved_ = 0, own_steps_.clear();
}

void Commands::attach(Document& document, LabelEditor& editor, labels::AutoBoxes* boxes, const std::string& path) {
    const json checked = checked_path(path);
    if (!checked.contains("path")) throw std::invalid_argument("the document does not lie below the folders that may be opened");
    const std::string now = checked["path"].get<std::string>();
    const bool again = !own_document_ && opened_ == now;  // the tab that was attached last: its record goes on
    own_boxes_.reset(), own_editor_.reset(), own_document_.reset();
    if (!again) journal_.clear(), journal_saved_ = 0, own_steps_.clear();
    if (!again || document_ != &document) segments_.reset();  // segments are of the points of one document
    attached_ = true;
    document_ = &document, editor_ = &editor, boxes_ = boxes;
    opened_ = now;
}

void Commands::detach() noexcept {
    if (!attached_) return;
    attached_ = false;
    own_boxes_.reset();
    document_ = nullptr, editor_ = nullptr, boxes_ = nullptr;  // `opened_` and the journal stay: the same tab may come back
}

json Commands::checked_path(const std::string& text) noexcept {
    try {
        try {
            const auto [folder, part] = datasets::split(text);
            return {{"path", datasets::join(allowed(folder).string(), part)}};
        } catch (const Refused& refused) {
            return failure(refused);
        }
    } catch (...) {
        return failure({"failed", "the path could not be checked"});
    }
}

labels::AutoBoxes& Commands::auto_boxes() {
    if (boxes_) return *boxes_;
    if (!own_boxes_) own_boxes_ = std::make_unique<labels::AutoBoxes>(*editor_);
    return *own_boxes_;
}

json Commands::state() {
    return {{"selected", editor_->selected()}, {"suggested_points", editor_->suggestions()}, {"can_undo", editor_->can_undo()}, {"can_redo", editor_->can_redo()},
            {"unsaved_changes", editor_->dirty()}};
}

// ---- choosing points

Points Commands::problem(const std::string& kind, const json& arguments) {
    const double gap = arguments.value("gap", document_->sequence() ? 0.5 : 0.2), radius = arguments.value("radius", 0.1);
    const std::size_t largest = arguments.value("largest", std::size_t{20});
    if (kind == "next_unlabeled") return editor_->next_unlabeled(gap);
    if (kind == "disagreeing") return editor_->disagreeing();
    if (kind == "islands") return editor_->islands(gap, largest);
    if (kind == "conflicts") return editor_->conflicts(radius);
    if (kind == "leftovers") return auto_boxes().leftovers();
    if (kind == "mixed_objects") return mixed_objects();
    if (kind == "mixed_segments") return mixed_segments();
    if (kind == "split_objects") return split_objects(arguments.value("gap", 0.15));
    Points out;  // strays: points labeled as a boxed object that lie outside its box
    std::map<std::size_t, std::vector<std::uint32_t>> by_frame;
    for (const auto& [where, ids] : auto_boxes().strays()) by_frame[where.first].insert(by_frame[where.first].end(), ids.begin(), ids.end());
    for (auto& [frame, ids] : by_frame) {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        out.push_back({frame, std::move(ids)});
    }
    return out;
}

namespace {

// The points of `points` for which test(world position) holds.
template <typename Test>
Points keep_where(const Document& document, const Points& points, Test test) {
    Points out;
    for (const auto& part : points) {
        const Frame& frame = const_cast<Document&>(document).frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids)
            if (test(frame.world(p))) ids.push_back(p);
        if (!ids.empty()) out.push_back({part.frame, std::move(ids)});
    }
    return out;
}

// World coordinates of some points: at most `most`, evenly taken.
std::vector<double> world_xyz(Document& document, const Points& points, std::size_t most) {
    const std::size_t total = count(points), step = std::max<std::size_t>(1, (total + most - 1) / std::max<std::size_t>(most, 1));
    std::vector<double> out;
    std::size_t k = 0;
    for (const auto& part : points) {
        const Frame& frame = document.frame(part.frame);
        for (const auto p : part.ids)
            if (k++ % step == 0) {
                const Eigen::Vector3d at = frame.world(p);
                out.insert(out.end(), {at[0], at[1], at[2]});
            }
    }
    return out;
}

Points of_classes(const Document& document, const Points& points, const std::set<std::uint16_t>& classes) {
    Points out;
    for (const auto& part : points) {
        const Frame& frame = const_cast<Document&>(document).frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids)
            if (classes.count(frame.cls(p))) ids.push_back(p);
        if (!ids.empty()) out.push_back({part.frame, std::move(ids)});
    }
    return out;
}

// a ∩ b, a ∪ b, a − b, frame by frame; ids sorted.
Points combine(const Points& a, const Points& b, char how) {
    std::map<std::size_t, std::pair<const std::vector<std::uint32_t>*, const std::vector<std::uint32_t>*>> by_frame;
    for (const auto& part : a) by_frame[part.frame].first = &part.ids;
    for (const auto& part : b) by_frame[part.frame].second = &part.ids;
    static const std::vector<std::uint32_t> none;
    Points out;
    for (const auto& [frame, both] : by_frame) {
        const auto& x = both.first ? *both.first : none;
        const auto& y = both.second ? *both.second : none;
        std::vector<std::uint32_t> ids;
        if (how == '&') std::set_intersection(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(ids));
        else if (how == '|') std::set_union(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(ids));
        else std::set_difference(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(ids));
        if (!ids.empty()) out.push_back({frame, std::move(ids)});
    }
    return out;
}

view::Camera camera_of(const json& arguments, const char* what) {
    view::Camera camera;
    const Eigen::Vector3d eye = point_of(need(arguments, "eye", what)), focus = point_of(need(arguments, "focus", what)), up = point_of(need(arguments, "up", what));
    if ((eye - focus).norm() < 1e-9 || up.norm() < 1e-9 || (eye - focus).normalized().cross(up.normalized()).norm() < 1e-9)
        throw Refused{"invalid_argument", "the camera must stand apart from what it looks at, and 'up' must not point along its view"};
    camera.place(eye, focus, up);
    return camera;
}

bool inside_polygon(const std::vector<Eigen::Vector2d>& corners, const Eigen::Vector2d& at) {  // even-odd
    bool in = false;
    for (std::size_t k = 0, last = corners.size() - 1; k < corners.size(); last = k++) {
        const auto& a = corners[k];
        const auto& b = corners[last];
        if ((a[1] > at[1]) != (b[1] > at[1]) && at[0] < (b[0] - a[0]) * (at[1] - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

}  // namespace

std::uint64_t Commands::selection_print() const {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&](std::uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (const auto& part : editor_->selection()) {
        mix(part.frame), mix(part.ids.size());
        std::uint64_t sum = 0;
        for (const auto p : part.ids) sum = sum * 31 + p;
        mix(sum);
    }
    return h;
}

void Commands::check_selection(const json& arguments) const {
    if (!arguments.contains("selection")) return;
    if (arguments["selection"].get<std::uint64_t>() != selection_id_ || selection_print() != selection_print_)
        throw Refused{"invalid_argument", "the selection is not the one `select` answered with: it changed since (by the user, or by another call); choose again"};
}

void Commands::mark_selection() {
    ++selection_id_;
    selection_print_ = selection_print();
}

Points Commands::find(const std::string& by, const json& arguments, bool& review, json& out) {
    Points found;
    if (by == "sphere") {
        found = editor_->within(point_of(need(arguments, "centre", "sphere")), need(arguments, "radius", "sphere").get<double>());
    } else if (by == "box") {
        const Eigen::Vector3d a = point_of(need(arguments, "low", "box")), b = point_of(need(arguments, "high", "box"));
        found = editor_->inside(a.cwiseMin(b), a.cwiseMax(b));
    } else if (by == "oriented_box") {  // a box turned about the vertical: what an axis-aligned one cannot cut
        const Eigen::Vector3d centre = point_of(need(arguments, "centre", "oriented_box")), size = point_of(need(arguments, "size", "oriented_box")) / 2;
        const double yaw = arguments.value("yaw", 0.0) * M_PI / 180.0, c = std::cos(yaw), s = std::sin(yaw);
        const Eigen::Vector3d reach(std::abs(c) * size[0] + std::abs(s) * size[1], std::abs(s) * size[0] + std::abs(c) * size[1], size[2]);
        found = keep_where(*document_, editor_->inside(centre - reach, centre + reach), [&](const Eigen::Vector3d& p) {
            const Eigen::Vector3d d = p - centre;
            return std::abs(c * d[0] + s * d[1]) <= size[0] && std::abs(-s * d[0] + c * d[1]) <= size[1] && std::abs(d[2]) <= size[2];
        });
    } else if (by == "class") {
        found = editor_->with_class(need(arguments, "class", "class").get<std::uint16_t>());
    } else if (by == "object") {
        found = editor_->with_object(need(arguments, "object", "object").get<std::uint32_t>());
    } else if (by == "rectangle") {
        const view::Camera camera = camera_of(arguments, "rectangle");
        const auto corner = [&](const char* name) { return Eigen::Vector2d(need(arguments, name, "rectangle")[0].get<double>(), arguments[name][1].get<double>()); };
        found = editor_->in_rectangle(camera, need(arguments, "width", "rectangle").get<double>(), need(arguments, "height", "rectangle").get<double>(), corner("a"), corner("b"),
                                      arguments.value("front_only", true), arguments.value("tolerance", 0.10));
    } else if (by == "polygon") {  // a lasso on the screen of a camera, as on a picture
        const view::Camera camera = camera_of(arguments, "polygon");
        const double width = need(arguments, "width", "polygon").get<double>(), height = need(arguments, "height", "polygon").get<double>();
        std::vector<Eigen::Vector2d> corners;
        for (const auto& corner : need(arguments, "outline", "polygon")) corners.emplace_back(corner[0].get<double>(), corner[1].get<double>());
        if (corners.size() < 3) throw Refused{"invalid_argument", "an outline needs three corners at least"};
        Eigen::Vector2d low = corners.front(), high = corners.front();
        for (const auto& corner : corners) low = low.cwiseMin(corner), high = high.cwiseMax(corner);
        found = keep_where(*document_, editor_->in_rectangle(camera, width, height, low, high, arguments.value("front_only", true), arguments.value("tolerance", 0.10)),
                           [&](const Eigen::Vector3d& p) {
                               const auto at = camera.project(p, width, height);
                               return at && inside_polygon(corners, *at);
                           });
    } else if (by == "smart") {
        found = smart(arguments, out);
    } else if (by == "photo") {
        found = photo_points(arguments);
    } else if (by == "segment") {
        found = segment_points(arguments);
    } else if (by == "streaks") {
        review = true, found = streaks(arguments);
    } else if (by == "outliers") {
        review = true, found = editor_->outliers(arguments.value("neighbours", std::size_t{16}), arguments.value("ratio", 2.0));
    } else if (by == "sparse") {
        review = true, found = editor_->sparse(need(arguments, "radius", "sparse").get<double>(), arguments.value("minimum", std::size_t{3}));
    } else if (by == "surplus") {
        review = true, found = editor_->surplus(arguments.value("leaf", 0.05));
    } else if (by == "ground" || by == "above_ground") {
        algo::GroundSettings settings;
        settings.cell = arguments.value("cell", settings.cell), settings.slope = arguments.value("slope", settings.slope);
        settings.tolerance = arguments.value("tolerance", settings.tolerance);
        review = true, found = editor_->ground(settings, by == "ground");
    } else {  // problem
        const std::string kind = need(arguments, "kind", "problem").get<std::string>();
        review = kind != "next_unlabeled";
        found = problem(kind, arguments);
    }
    if (arguments.contains("snap")) found = snapped(found, arguments["snap"].get<double>(), out);  // whole segments, never a part of one
    if (arguments.contains("of_class")) {  // only points of these classes: asked for by name, so the rules do not hold them back
        const auto wanted = arguments["of_class"].get<std::set<std::uint16_t>>();
        found = of_classes(*document_, found, wanted), review = true;
    }
    return found;
}

// Smart pick as the window does it, with what makes it work on dense clouds: a reach that shrinks until the points
// near fit, growing only inside a box, and stopping at labeled points or at points of given classes.
Points Commands::smart(const json& arguments, json& out) {
    SmartOptions options;
    const std::string mode = arguments.value("mode", "object");
    options.mode = mode == "plane" ? Smart::Plane : mode == "surface" ? Smart::Surface : Smart::Object;
    options.gap = arguments.value("gap", options.gap);
    options.reach = arguments.value("reach", options.reach), options.clearance = arguments.value("clearance", options.clearance);
    options.flatness = arguments.value("flatness", options.flatness);
    if (arguments.contains("radius")) options.radius = arguments["radius"].get<double>();  // plane: the patch fitted first
    if (arguments.contains("bend")) {  // as the window's one field does: the stop and, for a surface, the bend
        const double bend = arguments["bend"].get<double>();
        options.bend = bend > 0 ? std::optional<double>(bend) : std::nullopt;
        if (bend > 0) options.surface_bend = bend;
    }
    const Eigen::Vector3d point = point_of(need(arguments, "point", "smart"));
    // For this call only: what stops it, and where it may grow. All of it is put back as it was.
    struct Back {
        LabelEditor& editor;
        Rule rule;
        std::uint16_t rule_class;
        std::set<std::uint16_t> locked;
        Clip clip;
        ~Back() { editor.rule = rule, editor.rule_class = rule_class, editor.locked = std::move(locked), editor.set_clip(clip); }
    } back{*editor_, editor_->rule, editor_->rule_class, editor_->locked, editor_->clip()};
    if (arguments.value("stop_at_labels", false)) editor_->rule = Rule::Unlabeled;
    if (arguments.contains("stop_at_classes")) for (const auto number : arguments["stop_at_classes"].get<std::set<std::uint16_t>>()) editor_->locked.insert(number);
    if (arguments.contains("inside_low") != arguments.contains("inside_high")) throw Refused{"invalid_argument", "a box to grow inside needs both 'inside_low' and 'inside_high'"};
    if (arguments.contains("inside_low")) {
        const Eigen::Vector3d a = point_of(arguments["inside_low"]), b = point_of(arguments["inside_high"]);
        Clip clip = back.clip;
        clip.low = clip.low.cwiseMax(a.cwiseMin(b)), clip.high = clip.high.cwiseMin(a.cwiseMax(b));
        editor_->set_clip(clip);  // hides what lies outside, as the window's visible range does
    }
    const double asked = options.reach;
    SmartResult result = editor_->smart(point, options);
    const std::size_t first_near = result.near;
    for (int attempt = 0; attempt < 8 && result.why == SmartResult::Why::TooMany; ++attempt) {  // too many near: a smaller reach
        options.reach *= std::clamp(std::sqrt(0.8 * static_cast<double>(LabelEditor::kSmartLimit) / static_cast<double>(result.near)), 0.1, 0.9);
        result = editor_->smart(point, options);
    }
    static const char* why[] = {"found", "nothing there", "protected by the rules", "too many points"};
    out["smart"] = why[static_cast<int>(result.why)];
    if (options.reach != asked) {
        out["reach_asked"] = asked, out["reach_used"] = std::round(options.reach * 1000.0) / 1000.0;
        out["note"] = std::to_string(first_near) + " points lay within " + std::to_string(asked).substr(0, 5) + " m, more than " + std::to_string(LabelEditor::kSmartLimit) +
                      ": the search was made smaller";
    }
    if (result.why == SmartResult::Why::TooMany) out["points_near"] = result.near, out["hint"] = "give a smaller reach, or grow inside a box (inside_low, inside_high)";
    if (result.why == SmartResult::Why::Protected) out["hint"] = "the point nearest to `point` is labeled and the rules protect it: give of_class, or pick from a point without a label";
    return std::move(result.points);
}

json Commands::select(const json& arguments) {
    need_document();
    const std::string by = arguments["by"].get<std::string>(), how_text = arguments.value("how", "replace");
    json out = json::object();
    if (arguments.contains("of_class") && (by == "none" || by == "back" || by == "invert"))
        throw Refused{"invalid_argument", "of_class does not go with none, back or invert: choose by class, or by all with of_class"};
    if (by == "all" && arguments.contains("of_class")) {  // every point of these classes, whatever the rules say
        Points found;
        for (const auto number : arguments["of_class"].get<std::set<std::uint16_t>>()) found = combine(found, editor_->with_class(number), '|');
        out["found"] = count(found);
        if (how_text == "intersect") editor_->select(combine(editor_->selection(), found, '&'), Select::Replace, true);
        else editor_->select(found, how_text == "add" ? Select::Add : how_text == "remove" ? Select::Remove : Select::Replace, true);
    } else if (by == "none") {
        editor_->clear_selection();
    } else if (by == "all" && arguments.contains("snap")) {
        const Points found = snapped(editor_->all(), arguments["snap"].get<double>(), out);
        editor_->select(found, how_text == "add" ? Select::Add : how_text == "remove" ? Select::Remove : Select::Replace);
    } else if (by == "all") {
        editor_->select_all();
    } else if (by == "invert") {
        editor_->invert_selection();
    } else if (by == "back") {
        out["done"] = editor_->selection_back();
    } else {
        bool review = false;  // what is looked at for being wrong is chosen even where rules protect it
        const Points found = find(by, arguments, review, out);
        out["found"] = count(found);
        if (how_text == "intersect") {  // what was chosen and is found again
            editor_->select(combine(editor_->selection(), found, '&'), Select::Replace, true);
        } else {
            const Select how = how_text == "add" ? Select::Add : how_text == "remove" ? Select::Remove : Select::Replace;
            editor_->select(found, how, review);
            if (how == Select::Replace && !review && editor_->selected() < count(found)) {
                out["held_back_by_rules"] = count(found) - editor_->selected();
                out["hint"] = "labeled points are protected by the rule now in force. Leave them so unless they are wrong; to relabel points of a class that is "
                              "wrong there, give of_class with that class only";
            }
        }
    }
    mark_selection();
    const auto chosen = editor_->selection();
    out["selected"] = editor_->selected();
    out["selection"] = selection_id_;  // give it to label, points, objects or boxes: they refuse when the selection changed since
    if (const auto bounds = editor_->bounds(chosen)) out["low"] = triple(bounds->first), out["high"] = triple(bounds->second);
    if (!chosen.empty()) {  // what is chosen, by class: the most frequent ones
        std::map<std::uint16_t, std::size_t> by_class;
        for (const auto& part : chosen) {
            const Frame& frame = document_->frame(part.frame);
            for (const auto p : part.ids) ++by_class[frame.cls(p)];
        }
        std::vector<std::pair<std::uint16_t, std::size_t>> rows(by_class.begin(), by_class.end());
        std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        json classes = json::array();
        for (std::size_t k = 0; k < std::min<std::size_t>(rows.size(), 8); ++k)
            classes.push_back({{"class", rows[k].first}, {"name", rows[k].first ? data(document_->classes().name(rows[k].first)) : json("no label")}, {"points", rows[k].second}});
        out["classes"] = std::move(classes), out["frames"] = chosen.size();
    }
    return out;
}

// ---- labels

json Commands::label(const json& arguments) {
    need_document();
    const auto number = arguments["class"].get<std::uint16_t>();
    const std::string where = arguments.value("where", "selection");
    const bool direct = arguments.value("as", "suggestion") == "label", sphere = where == "sphere";
    const bool overwrite = arguments.value("overwrite", false) || arguments.contains("overwrite_classes");
    const bool dry = arguments.value("dry_run", false);
    if (direct && !options_.edits) throw Refused{"not_allowed", "labels are given as suggestions here, for the user to accept"};
    if (overwrite && !direct) throw Refused{"invalid_argument", "a suggestion goes only where there is no label: `overwrite` needs \"as\": \"label\""};
    if (number == labels::kUnlabeled && !direct) throw Refused{"invalid_argument", "taking a label away is no suggestion: class 0 needs \"as\": \"label\""};
    if (number != labels::kUnlabeled && !document_->classes().contains(number)) throw Refused{"invalid_argument", "there is no class of that number: see class_stats"};
    if (arguments.contains("choose") && sphere) throw Refused{"invalid_argument", "give either a sphere or `choose`, not both"};
    if (arguments.contains("object") && (arguments.value("own_object", false) || !direct || number == labels::kUnlabeled))
        throw Refused{"invalid_argument", "`object` puts labels into an object that is there: not with own_object, a suggestion or class 0"};
    // One frame only, when asked: as the window's "label this frame only"; and over labels, when asked: for this call.
    struct Back {
        LabelEditor& editor;
        std::optional<std::size_t> frame;
        Rule rule;
        ~Back() { editor.paint_frame = frame, editor.rule = rule; }
    } back{*editor_, editor_->paint_frame, editor_->rule};
    if (arguments.contains("frame")) {
        const std::size_t frame = arguments["frame"].get<std::size_t>();
        if (!std::binary_search(editor_->shown().begin(), editor_->shown().end(), frame)) throw Refused{"invalid_argument", "that frame is not among those looked at (the window may have moved on: `open` with first_frame chooses it again; `info` tells which are looked at)"};
        editor_->paint_frame = frame;
    }
    const auto of_frame = [&](Points all) {
        if (editor_->paint_frame) std::erase_if(all, [&](const auto& part) { return part.frame != *editor_->paint_frame; });
        return all;
    };
    json out;
    // Choosing and labeling in one call: nothing can come between them.
    if (arguments.contains("choose")) {
        json chosen = arguments["choose"];
        if (!chosen.contains("by")) throw Refused{"invalid_argument", "`choose` needs 'by', as `select` takes it"};
        chosen.erase("how");
        if (arguments.contains("overwrite_classes") && !chosen.contains("of_class") && chosen["by"] != "none" && chosen["by"] != "back" && chosen["by"] != "invert") {
            auto wanted = arguments["overwrite_classes"].get<std::set<std::uint16_t>>();  // what is to be labeled over is chosen, and what has no label
            wanted.insert(labels::kUnlabeled);
            chosen["of_class"] = wanted;
        }
        out["chosen"] = select(chosen);
        out["chosen"].erase("selection");
    } else if (!sphere) {
        check_selection(arguments);
        if (!editor_->selected()) throw Refused{"invalid_argument", "nothing is chosen: use `select` first (and look at what it answered: rules may hold labeled points back), give `choose`, or a sphere"};
    }
    if (overwrite) editor_->rule = Rule::All;  // locked classes stay as they are
    Points points;
    if (sphere) points = of_frame(editor_->within(point_of(need(arguments, "centre", "sphere")), need(arguments, "radius", "sphere").get<double>()));
    else points = of_frame(editor_->selection());
    if (direct) {
        const std::size_t asked = count(points);
        Points allowed;
        if (number == labels::kUnlabeled) {  // as the editor does: protection keeps points from being relabeled, never from being cleared
            const Rule kept = std::exchange(editor_->rule, Rule::All);
            allowed = editor_->writable(points);
            editor_->rule = kept;
        } else {
            allowed = editor_->writable(points);
        }
        if (arguments.contains("overwrite_classes")) {  // over these classes only; the rest keeps its labels
            auto over = arguments["overwrite_classes"].get<std::set<std::uint16_t>>();
            over.insert(labels::kUnlabeled);
            allowed = of_classes(*document_, allowed, over);
        }
        allowed = guarded(allowed, number, arguments, out);
        out["kept"] = asked - count(allowed);
        if (dry) {  // what would change, and nothing changed: the selection stays as it is
            out["would_change"] = count(allowed), out["dry_run"] = true;
            out.update(state());
            return out;
        }
        std::optional<std::uint32_t> object;
        if (number == labels::kUnlabeled) object = 0;
        else if (arguments.value("own_object", false)) object = editor_->next_object();
        else if (arguments.contains("object")) object = arguments["object"].get<std::uint32_t>();
        out["changed"] = editor_->assign(allowed, number, object);
        if (!sphere) editor_->clear_selection();
        if (object && *object && out["changed"].get<std::size_t>()) {  // a new or grown object: how many pieces it lies in now
            out["object"] = *object;
            const auto pieces = algo::components(world_xyz(*document_, editor_->with_object(*object), 500'000), 0.15);
            if (!pieces.empty()) {
                const auto n = *std::max_element(pieces.begin(), pieces.end()) + 1;
                out["pieces"] = n;
                if (n > 1) out["check"] = "the object lies in " + std::to_string(n) + " pieces more than 15 cm apart: look with find_problems split_objects whether a piece belongs to something else";
            }
        }
        if (out["kept"].get<std::size_t>() && !overwrite && !out.contains("hint"))
            out["hint"] = "points kept their labels because the rules protect them. If they really are this class, give overwrite_classes with the classes that are wrong there";
    } else {  // pale labels on points that have none, whatever the rule says otherwise
        const Rule kept = std::exchange(editor_->rule, Rule::Unlabeled);
        const Points free = editor_->writable(points);
        editor_->rule = kept;
        if (dry) {
            out["would_change"] = count(free), out["dry_run"] = true, out["as"] = "suggestion";
            out.update(state());
            return out;
        }
        const std::size_t changed = editor_->assign(free, number, std::nullopt, true);
        if (!sphere) editor_->clear_selection();
        out["changed"] = changed, out["kept"] = count(points) - count(free), out["as"] = "suggestion";
    }
    mark_selection();
    out.update(state());
    return out;
}

json Commands::suggestions(const json& arguments) {
    Document& document = need_document();
    const std::string action = arguments["action"].get<std::string>();
    const double radius = arguments.value("radius", 0.1);
    json out = {{"action", action}};
    if (action == "accept") {
        if (!options_.edits) throw Refused{"not_allowed", "suggestions are accepted by the user"};
        out["changed"] = editor_->accept(arguments.value("score", 0.6));
    } else if (action == "reject") {
        out["changed"] = editor_->reject();
    } else if (action == "fill_gaps") {
        if (arguments.value("within", "") == "segments") {
            out["changed"] = fill_segments(arguments.value("purity", 0.8), arguments.value("share", 0.3));
        } else if (arguments.contains("low") || arguments.contains("high")) {  // a part of the world, taken whole
            if (arguments.contains("low") != arguments.contains("high")) throw Refused{"invalid_argument", "a part of the world needs both 'low' and 'high'"};
            const Eigen::Vector3d a = point_of(arguments["low"]), b = point_of(arguments["high"]);
            const Points part = editor_->inside(a.cwiseMin(b), a.cwiseMax(b));
            out["changed"] = editor_->fill_gaps(radius, &part);
        } else {
            out["changed"] = editor_->fill_gaps(radius);
        }
    } else if (action == "propagate") {
        if (!document.sequence() || !document.sequence()->poses()) throw Refused{"invalid_argument", "carrying labels to other frames needs frames with poses"};
        for (std::size_t index = 0; index < document.size(); ++index) check_frame(index);  // every frame is read
        const auto carried = editor_->propagate(radius, progress);
        out["points"] = carried.points, out["frames"] = carried.frames;
    } else {  // import
        const fs::path from = allowed(need(arguments, "path", "import").get<std::string>());
        std::error_code ec;
        if (fs::is_directory(from, ec))  // one file a frame, by the frame's name: none of them may lead out
            for (std::size_t index = 0; index < document.size(); ++index)
                for (const char* ending : {".label", ".npz", ".npy", ".txt"}) check_link(from / (document.name(index) + ending));
        if (fs::is_directory(from, ec) && document.sequence())
            for (std::size_t index = 0; index < document.size(); ++index) check_frame(index);
        const auto read = editor_->import_labels(from, progress);
        out["points"] = read.points, out["frames"] = read.frames;
    }
    out.update(state());
    return out;
}

// ---- objects and boxes

json Commands::objects(const json& arguments) {
    need_document();
    const std::string action = arguments["action"].get<std::string>();
    json out = {{"action", action}};
    if (action == "split") {
        const auto done = editor_->split_objects(need(arguments, "class", "split").get<std::uint16_t>(), box_options(arguments));
        out["objects"] = done.objects, out["points_in_small_groups"] = done.small;
    } else if (action == "merge_selection") {
        check_selection(arguments);
        if (!editor_->selected()) throw Refused{"invalid_argument", "nothing is chosen: use `select` first"};
        out["changed"] = editor_->merge_selection();
    } else if (action == "set_class") {  // an object and its boxes become another class; it stays the same object
        const auto object = need(arguments, "object", "set_class").get<std::uint32_t>();
        const auto number = need(arguments, "class", "set_class").get<std::uint16_t>();
        if (!document_->classes().contains(number)) throw Refused{"invalid_argument", "there is no class of that number: see class_stats"};
        if (editor_->locked.count(number)) throw Refused{"not_allowed", "that class is locked"};
        const Points members = editor_->with_object(object);
        if (members.empty()) throw Refused{"invalid_argument", "no point of the frames looked at belongs to that object: see list_objects"};
        for (const auto& part : members)
            for (const auto p : part.ids)
                if (editor_->locked.count(document_->frame(part.frame).cls(p))) throw Refused{"not_allowed", "points of that object are of a locked class"};
        const LabelEditor::Step step(*editor_);
        out["changed"] = editor_->assign(members, number, object);
        std::size_t boxes = 0;
        for (const auto index : editor_->shown()) {
            if (std::none_of(document_->frame(index).boxes.begin(), document_->frame(index).boxes.end(), [&](const labels::Box& box) { return box.instance == object; })) continue;
            for (auto& box : editor_->edit_boxes(index))
                if (box.instance == object) box.cls = number, ++boxes;
        }
        out["boxes"] = boxes;
    } else if (action == "dissolve") {
        out["changed"] = editor_->dissolve(editor_->with_object(need(arguments, "object", "dissolve").get<std::uint32_t>()));
    } else {
        out["changed"] = auto_boxes().take_leftovers(progress);
    }
    out.update(state());
    return out;
}

json Commands::boxes(const json& arguments) {
    Document& document = need_document();
    const std::string action = arguments["action"].get<std::string>();
    const BoxOptions options = box_options(arguments);
    json out = {{"action", action}};
    const auto which = [&]() -> std::pair<std::size_t, std::size_t> {  // a box of a frame looked at
        const std::size_t frame = need(arguments, "frame", action.c_str()).get<std::size_t>(), box = need(arguments, "box", action.c_str()).get<std::size_t>();
        const auto& shown = editor_->shown();
        if (!std::binary_search(shown.begin(), shown.end(), frame)) throw Refused{"invalid_argument", "that frame is not among those looked at (the window may have moved on: `open` with first_frame chooses it again; `info` tells which are looked at)"};
        if (box >= document.frame(frame).boxes.size()) throw Refused{"invalid_argument", "that frame has no box of that index: see list_boxes"};
        return {frame, box};
    };
    if (action == "for_class") {
        const auto made = editor_->boxes_for_class(need(arguments, "class", "for_class").get<std::uint16_t>(), options);
        out["boxes"] = made.boxes, out["stray_points"] = made.strays;
    } else if (action == "for_objects") {
        const auto made = editor_->boxes_for_objects(options);
        out["boxes"] = made.boxes, out["stray_points"] = made.strays;
    } else if (action == "from_selection") {
        check_selection(arguments);
        if (!editor_->selected()) throw Refused{"invalid_argument", "nothing is chosen: use `select` first"};
        const auto made = editor_->box_from_selection(options);
        out["boxes"] = made ? 1 : 0;
        if (made) out["frame"] = made->first, out["box"] = made->second;
    } else if (action == "refit") {
        const auto [frame, box] = which();
        out["done"] = editor_->refit(frame, box, options);
    } else if (action == "add") {  // by numbers, where no points say it
        const std::size_t frame = need(arguments, "frame", "add").get<std::size_t>();
        if (!std::binary_search(editor_->shown().begin(), editor_->shown().end(), frame)) throw Refused{"invalid_argument", "that frame is not among those looked at (the window may have moved on: `open` with first_frame chooses it again; `info` tells which are looked at)"};
        labels::Box world;
        world.cls = need(arguments, "class", "add").get<std::uint16_t>();
        if (!document.classes().contains(world.cls)) throw Refused{"invalid_argument", "there is no class of that number: see class_stats"};
        need(arguments, "centre", "add"), need(arguments, "size", "add");
        for (std::size_t a = 0; a < 3; ++a) world.center[a] = arguments["centre"][a].get<double>(), world.size[a] = arguments["size"][a].get<double>();
        world.yaw = arguments.value("yaw", 0.0) * M_PI / 180.0;
        world.instance = arguments.value("object", std::uint32_t{0});
        world.extra["key"] = true, world.extra["source"] = "mcp";
        const LabelEditor::Step step(*editor_);
        auto& of_frame = editor_->edit_boxes(frame);
        of_frame.push_back(labels::moved(world, document.frame(frame).pose.inverse()));
        out["boxes"] = 1, out["frame"] = frame, out["box"] = of_frame.size() - 1;
    } else if (action == "set") {
        const auto [frame, box] = which();
        if (!arguments.contains("centre") && !arguments.contains("size") && !arguments.contains("yaw") && !arguments.contains("class"))
            throw Refused{"invalid_argument", "say what to set: centre, size, yaw or class"};
        const LabelEditor::Step step(*editor_);  // one step, whatever is set
        if (arguments.contains("class")) {
            const auto number = arguments["class"].get<std::uint16_t>();
            if (!document.classes().contains(number)) throw Refused{"invalid_argument", "there is no class of that number: see class_stats"};
            editor_->edit_boxes(frame).at(box).cls = number;
        }
        labels::Box world = editor_->world_box(frame, box);
        for (std::size_t a = 0; a < 3; ++a) {
            if (arguments.contains("centre")) world.center[a] = arguments["centre"][a].get<double>();
            if (arguments.contains("size")) world.size[a] = arguments["size"][a].get<double>();
        }
        if (arguments.contains("yaw")) world.yaw = arguments["yaw"].get<double>() * M_PI / 180.0;
        editor_->set_box(frame, box, world);
        out["done"] = true;
    } else if (action == "delete") {
        const auto [frame, box] = which();
        editor_->delete_box(frame, box);
        out["done"] = true;
    } else {  // track, track_again
        if (!document.sequence() || !document.sequence()->poses()) throw Refused{"invalid_argument", "following boxes needs frames with poses"};
        labels::AutoBoxSettings settings = auto_boxes().settings();
        settings.gap = options.gap, settings.min_points = options.min_points;
        settings.reach = arguments.value("reach", settings.reach), settings.accept = arguments.value("score", settings.accept);
        auto_boxes().set(settings);
        labels::AutoBoxSummary summary;
        if (action == "track") {
            summary = auto_boxes().track(arguments.value("direction", "forward") == "backward" ? -1 : 1, progress);
        } else {
            const auto [frame, box] = which();
            summary = auto_boxes().again(frame, box, progress);
            out["points_released"] = summary.released;
        }
        out["started"] = summary.started, out["followed"] = summary.followed, out["unsure"] = summary.unsure, out["lost"] = summary.lost;
    }
    out.update(state());
    return out;
}

// ---- classes, and the points themselves

json Commands::class_list(const json& arguments) {
    Document& document = need_document();
    const std::string action = arguments["action"].get<std::string>();
    if (action != "add" && !options_.edits) throw Refused{"not_allowed", "existing classes are changed by the user here; a new class can be added"};
    const labels::ClassList& classes = document.classes();
    const auto colour = [&]() -> std::optional<std::vector<int>> {
        if (!arguments.contains("rgb")) return std::nullopt;
        return arguments["rgb"].get<std::vector<int>>();
    };
    const auto named = [&] {  // a name fit to be shown and written: no control characters, not empty
        std::string name = harmless(arguments["name"].get<std::string>(), 64);
        if (name.find_first_not_of(' ') == std::string::npos) throw Refused{"invalid_argument", "a class needs a name"};
        return name;
    };
    const auto other_of_name = [&](const std::string& name, long but) {
        for (const auto number : classes.numbers())
            if (number != but && classes.name(number) == name) throw Refused{"invalid_argument", "there is a class of that name already: number " + std::to_string(number)};
    };
    json out = {{"action", action}};
    if (action == "add") {
        const std::string name = (need(arguments, "name", "add"), named());
        const long number = arguments.contains("number") ? arguments["number"].get<long>() : static_cast<long>(classes.next_free());
        if (classes.contains(number)) throw Refused{"invalid_argument", "there is a class of that number already: leave the number out, or edit that class"};
        other_of_name(name, 0);
        const LabelEditor::Step step(*editor_);
        editor_->edit_classes().set(number, name, colour(), arguments.contains("role") ? *labels::role_from(arguments["role"].get<std::string>()) : labels::guess_role(name));
        out["number"] = number;
    } else if (action == "preset") {
        const std::string preset = need(arguments, "preset", "preset").get<std::string>();
        const LabelEditor::Step step(*editor_);
        editor_->edit_classes() = labels::ClassList(preset);
    } else {  // edit, remove
        const long number = need(arguments, "number", action.c_str()).get<long>();
        if (!classes.contains(number)) throw Refused{"invalid_argument", "there is no class of that number: see class_stats"};
        if (action == "remove") {
            if (classes.size() < 2) throw Refused{"invalid_argument", "the last class stays"};
            const LabelEditor::Step step(*editor_);
            editor_->edit_classes().remove(number);
        } else {
            if (!arguments.contains("name") && !arguments.contains("rgb") && !arguments.contains("role")) throw Refused{"invalid_argument", "say what to change: name, rgb or role"};
            const labels::ClassInfo now = *classes.find(number);
            const std::string name = arguments.contains("name") ? named() : now.name;
            other_of_name(name, number);
            const LabelEditor::Step step(*editor_);
            editor_->edit_classes().set(number, name, arguments.contains("rgb") ? colour() : std::optional<std::vector<int>>(now.rgb),
                                        arguments.contains("role") ? *labels::role_from(arguments["role"].get<std::string>()) : now.role, now.wins, now.soft);
        }
        out["number"] = number;
    }
    out["classes"] = document.classes().size();
    out.update(state());
    return out;
}

json Commands::points(const json& arguments) {
    Document& document = need_document();
    if (!options_.edits) throw Refused{"not_allowed", "points are not changed here"};
    if (document.sequence()) throw Refused{"invalid_argument", "frames of a sequence are never changed: points are taken out of single clouds only"};
    check_selection(arguments);
    if (!editor_->selected()) throw Refused{"invalid_argument", "nothing is chosen: use `select` first"};
    const std::size_t gone = editor_->remove(editor_->selection());
    editor_->clear_selection();
    json out = {{"action", "delete_selection"}, {"changed", gone}, {"points_left", editor_->points_left()}};
    out.update(state());
    return out;
}

// ---- what is shown

json Commands::clip_state() const {
    const Clip& now = editor_->clip();
    json out = json::object();
    if (now.everything()) return {{"everything", true}};
    const auto bounded = [](const Eigen::Vector3d& v, double limit) {
        json row = json::array();
        for (int a = 0; a < 3; ++a) row.push_back(std::abs(v[a]) >= limit ? json(nullptr) : json(std::round(v[a] * 1e6) / 1e6));
        return row;
    };
    out["low"] = bounded(now.low, 1e6), out["high"] = bounded(now.high, 1e6);
    if (now.sliced) {
        out["slice_axis"] = std::string(1, "xyz"[now.axis]), out["slice_at"] = now.position, out["keep"] = now.below ? "below" : "above";
        if (now.tilt[0] != 0 || now.tilt[1] != 0) out["tilt"] = {now.tilt[0], now.tilt[1]}, out["through"] = triple(now.centre);
    }
    return out;
}

json Commands::clip(const json& arguments) {
    Document& document = need_document();
    const std::string action = arguments.value("action", "show");
    if (action != "show") {
        Clip next;  // everything
        if (action == "set") {
            if (arguments.contains("low")) next.low = point_of(arguments["low"]);
            if (arguments.contains("high")) next.high = point_of(arguments["high"]);
            if ((next.low.array() > next.high.array()).any()) throw Refused{"invalid_argument", "'low' must lie below 'high' on every axis"};
            if (arguments.contains("slice_axis") != arguments.contains("slice_at")) throw Refused{"invalid_argument", "a slice needs both 'slice_axis' and 'slice_at'"};
            if (!arguments.contains("slice_axis") && (arguments.contains("keep") || arguments.contains("tilt") || arguments.contains("through")))
                throw Refused{"invalid_argument", "keep, tilt and through belong to a slice: give slice_axis and slice_at"};
            if (arguments.contains("slice_axis")) {
                next.sliced = true;
                next.axis = static_cast<int>(std::string("xyz").find(arguments["slice_axis"].get<std::string>()));
                next.position = arguments["slice_at"].get<double>(), next.below = arguments.value("keep", "below") == "below";
                if (arguments.contains("tilt")) next.tilt = {arguments["tilt"][0].get<double>(), arguments["tilt"][1].get<double>()};
                if (arguments.contains("through")) {
                    next.centre = point_of(arguments["through"]);
                } else {  // the middle of what is looked at
                    view::Bounds all;
                    for (const auto index : editor_->shown())
                        if (!document.frame(index).bounds.empty()) all.add(document.frame(index).bounds.carried(document.frame(index).pose));
                    if (!all.empty()) next.centre = all.centre();
                }
            }
        }
        if (show_clip) {
            if (!show_clip(next)) throw Refused{"failed", "the window could not show that"};
        } else {
            editor_->set_clip(next);
        }
    }
    std::size_t shown = 0, total = 0;
    const Clip& now = editor_->clip();
    for (const auto index : editor_->shown()) {
        const Frame& frame = document.frame(index);
        for (std::size_t p = 0; p < frame.size(); ++p)
            if (!frame.gone(p)) ++total, shown += now.everything() || now.keeps(frame.world(p));
    }
    return {{"clip", clip_state()}, {"points_shown", shown}, {"points_hidden", total - shown}, {"selected", editor_->selected()}};
}

// ---- a snapshot for measuring

json Commands::snapshot(const json& arguments) {
    Document& document = need_document();
    if (eval_.empty()) throw Refused{"not_allowed", "no evaluation folder was given"};
    const std::string name = arguments["name"].get<std::string>();
    if (name.front() == '.' || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '_' || c == '-'; }))
        throw Refused{"invalid_argument", "a snapshot's name may hold letters, digits, '.', '_' and '-', and does not begin with '.'"};
    const fs::path folder = eval_ / name;
    std::error_code ec;
    for (const fs::path& place : {folder, folder / "labels", folder / "boxes"})  // nothing is written through a link
        if (fs::symlink_status(place, ec).type() == fs::file_type::symlink) throw Refused{"not_allowed", "a folder of the snapshot is a link: nothing is written through links"};
    fs::create_directories(folder);
    const auto file = [&](const fs::path& path) {
        if (fs::symlink_status(path, ec).type() == fs::file_type::symlink) throw Refused{"not_allowed", "a file of the snapshot is a link: nothing is written through links"};
        return path;
    };
    json written = json::array(), frames = json::array();
    std::size_t labeled = 0, suggested = 0, points = 0;
    const auto* sequence = document.sequence();
    const std::size_t total = document.size();
    for (std::size_t index = 0; index < total; ++index) {
        if (!document.loaded(index)) continue;  // frames never read keep the labels of their files
        if (progress) progress(index, total);
        const Frame& frame = document.frame(index);
        const std::size_t size = frame.size();
        std::size_t own_labeled = 0, own_suggested = 0;
        for (std::size_t p = 0; p < size; ++p) own_labeled += frame.cls(p) != 0, own_suggested += frame.suggested(p);
        labeled += own_labeled, suggested += own_suggested, points += size;
        // the words as a .label file holds them: class | object << 16, zero without a label
        const std::vector<std::uint32_t> none(frame.labels.empty() ? size : 0, 0u);
        const std::uint32_t* words = frame.labels.empty() ? none.data() : frame.labels.data();
        if (sequence) {
            fs::create_directories(folder / "labels");
            const fs::path path = file(folder / "labels" / (document.name(index) + ".label"));
            io::write_replacing(path, [&](std::ostream& out) { out.write(reinterpret_cast<const char*>(words), static_cast<std::streamsize>(size * sizeof(std::uint32_t))); });
            written.push_back(data(path.lexically_relative(folder).string()));
        } else {
            std::vector<std::uint32_t> pending, removed;
            for (std::size_t p = 0; p < size; ++p) {
                if (frame.suggested(p)) pending.push_back(static_cast<std::uint32_t>(p));
                if (frame.gone(p)) removed.push_back(static_cast<std::uint32_t>(p));
            }
            io::write_npz_compressed(file(folder / "labels.npz"), {{"words", {size}, io::Scalar::U4, words},
                                                                   {"pending", {pending.size()}, io::Scalar::U4, pending.data()},
                                                                   {"removed", {removed.size()}, io::Scalar::U4, removed.data()}});
            written.push_back(data("labels.npz"));
        }
        if (!frame.boxes.empty()) {
            fs::create_directories(folder / "boxes");
            const fs::path path = file(folder / "boxes" / ((sequence ? document.name(index) : std::string("boxes")) + ".json"));
            labels::save_boxes(path, frame.boxes, document.classes(), sequence ? std::optional<std::string>(document.name(index)) : std::nullopt);
            written.push_back(data(path.lexically_relative(folder).string()));
        }
        frames.push_back({{"frame", index}, {"points", size}, {"labeled", own_labeled}, {"suggested", own_suggested}, {"boxes", frame.boxes.size()}});
    }
    document.classes().save(file(folder / "classes.yaml"));
    const Session all = session();
    json manifest = {{"at", utc(std::chrono::system_clock::now())}, {"document", opened_}, {"kind", sequence ? "frames" : "cloud"},
                     {"format", sequence ? "labels/<frame>.label: uint32 a point, class | object << 16 (SemanticKITTI); boxes/<frame>.json"
                                         : "labels.npz: words (uint32 a point, class | object << 16), pending and removed (numbers of points); boxes/boxes.json"},
                     {"frames", std::move(frames)}, {"points", points}, {"labeled", labeled}, {"suggested", suggested},
                     {"calls", {{"calls", all.calls}, {"failed", all.failed}, {"tool_seconds", all.tool_seconds}, {"seconds_since_first_call", all.seconds_since_first_call},
                                {"changing_calls", journal_.size()}}}};
    io::write_replacing(file(folder / "snapshot.json"), [&](std::ostream& out) { out << manifest.dump(1) << "\n"; });
    return {{"written", true}, {"into", data(name)}, {"files", written.size() + 2}, {"points", points}, {"labeled", labeled}, {"suggested", suggested}};
}

// ---- rules and history

json Commands::rules(const json& arguments) {
    need_document();
    if (options_.window && !options_.control && !arguments.empty()) throw Refused{"not_allowed", "in a window the rules of labeling are the user's: they are set there"};
    if (arguments.contains("rule")) {
        const std::string rule = arguments["rule"].get<std::string>();
        if (rule == "only" && !arguments.contains("rule_class")) throw Refused{"invalid_argument", "the rule 'only' needs 'rule_class'"};
        editor_->rule = rule == "all" ? Rule::All : rule == "only" ? Rule::Only : Rule::Unlabeled;
    }
    if (arguments.contains("rule_class")) editor_->rule_class = arguments["rule_class"].get<std::uint16_t>();
    for (const auto& [name, set] : {std::pair<const char*, std::set<std::uint16_t>*>{"locked", &editor_->locked}, {"hidden", &editor_->hidden}})
        if (arguments.contains(name)) *set = arguments[name].get<std::set<std::uint16_t>>();
    json out = {{"rule", editor_->rule == Rule::All ? "all" : editor_->rule == Rule::Only ? "only" : "unlabeled"}};
    if (editor_->rule == Rule::Only) out["rule_class"] = editor_->rule_class;
    out["locked"] = editor_->locked, out["hidden"] = editor_->hidden;
    return out;
}

json Commands::history(const json& arguments) {
    need_document();
    const bool undo = arguments["action"] == "undo";
    // In a window the user works on the same document: only steps made through here are taken back through here.
    if (const std::uint64_t step = undo ? editor_->undo_step() : editor_->redo_step(); options_.window && !options_.control && step != 0 && !own_steps_.count(step))
        throw Refused{"not_allowed", undo ? "the last change is the user's own: it is taken back in the window" : "what would be made again is the user's own step: that is done in the window"};
    json out = {{"action", undo ? "undo" : "redo"}, {"done", undo ? editor_->undo() : editor_->redo()}};
    out.update(state());
    return out;
}

json Commands::view(const json& arguments) {
    need_document();
    if (!(options_.window && options_.control) || !show_view) throw Refused{"not_allowed", "the view is the user's here"};
    if (arguments.contains("centre") != arguments.contains("span")) throw Refused{"invalid_argument", "a place to look at needs both 'centre' and 'span'"};
    if (!show_view(arguments)) throw Refused{"failed", "the view could not be changed"};
    return {{"done", true}};
}

// ---- writing

fs::path Commands::work_folder() const {
    if (const auto* sequence = document_->sequence()) return sequence->work_folder();
    return fs::absolute(document_->path()).parent_path();
}

// A file about to be written must lie in the work folder itself - no link on the way may lead out of it - and must
// not be a link.
void Commands::check_target(const fs::path& path) const {
    std::error_code ec;
    const fs::path work = fs::weakly_canonical(work_folder(), ec);
    if (ec || !inside(work)) throw Refused{"not_allowed", "the work folder lies outside the folders this program may write to"};
    if (fs::symlink_status(path, ec).type() == fs::file_type::symlink) throw Refused{"not_allowed", "a file this would write is a link: nothing is written through links"};
    const fs::path real = fs::weakly_canonical(path.parent_path(), ec) / path.filename();
    if (ec || !below(work, real)) throw Refused{"not_allowed", "a file this would write lies outside the document's work folder"};
}

std::string Commands::state_word(const std::string& what) const {
    std::string all = what + "\n" + opened_ + "\n";
    for (std::size_t index = 0; index < document_->size(); ++index)
        if (document_->loaded(index)) {
            const Frame& frame = const_cast<Document&>(*document_).frame(index);
            all += std::to_string(index) + ":" + std::to_string(frame.label_state) + "," + std::to_string(frame.box_state) + "," + std::to_string(frame.point_state) + "/" +
                   std::to_string(frame.saved_labels) + "," + std::to_string(frame.saved_boxes) + ";";  // what is on disk counts too: a word serves once
        }
    all += document_->classes().dumps() + (editor_->dirty() ? "*" : "") + std::to_string(journal_saved_);
    return io::md5_hex(all).substr(0, 12);
}

json Commands::save(const json& arguments) {
    Document& document = need_document();
    if (!options_.writes) throw Refused{"not_allowed", "nothing is written here"};
    if (attached_ && !options_.window) throw Refused{"not_allowed", "this document is shown in a window: it is saved there, by the person at the computer"};
    if (document.wide_objects()) throw Refused{"failed", "the file holds object numbers past 65,535, which would be cut off: nothing is written"};
    const auto* sequence = document.sequence();
    const bool by_window = attached_ && save_document;  // a window saves in its own way, clouds too
    // A cloud whose points were deleted is written anew, to a file of its own: never over the one it was opened from.
    if (!sequence && editor_->removed() && !by_window) {
        if (!arguments.contains("as")) throw Refused{"invalid_argument", "points were deleted: the cloud is written anew, to a new file beside it: give `as`"};
        const std::string text = arguments["as"].get<std::string>();
        if (text.find('\0') != std::string::npos || !fs::path(text).is_absolute()) throw Refused{"invalid_argument", "`as` must be an absolute path"};
        std::error_code ec;
        const fs::path target = fs::weakly_canonical(fs::path(text), ec);
        if (ec || target.parent_path() != fs::weakly_canonical(work_folder(), ec)) throw Refused{"not_allowed", "the new file must lie right beside the cloud"};
        if (fs::exists(fs::symlink_status(target, ec))) throw Refused{"not_allowed", "there is a file of that name already: nothing is written over"};
        check_target(target);
        switch (io::format_of_extension(target)) {  // a file that holds points, by its ending
            case io::Format::Pcd: case io::Format::Ply: case io::Format::Xyz: case io::Format::Npy: case io::Format::Npz: case io::Format::Bin: case io::Format::Las: break;
            default: throw Refused{"invalid_argument", "a cloud cannot be written to a file of that ending: use .pcd, .ply, .xyz, .npy, .npz, .bin or .las"};
        }
        if (editor_->points_left() == 0) throw Refused{"invalid_argument", "every point is deleted: there is nothing to save"};
        const std::string word = state_word("save as " + target.string());
        if (!arguments.contains("confirm")) {
            json lacking = json::array();
            try {
                for (const auto& name : editor_->losses(target)) {
                    if (lacking.size() >= limits_.list) break;
                    lacking.push_back(data(name));
                }
            } catch (const std::exception&) {
                throw Refused{"invalid_argument", "a cloud cannot be written to a file of that ending"};
            }
            return {{"written", false}, {"would_write", {{"count", 1}, {"truncated", false}, {"items", json::array({data(target.filename().string())})}}},
                    {"points_left", editor_->points_left()}, {"points_deleted", editor_->removed()}, {"would_lack", std::move(lacking)}, {"confirm", word}};
        }
        if (arguments["confirm"].get<std::string>() != word)
            throw Refused{"invalid_argument", "that word does not confirm this save: the document or the name changed since"};
        editor_->save_as(target);
        opened_ = target.string();  // it is this document's file from now on
        return {{"written", true}, {"files", 1}, {"unsaved_changes", editor_->dirty()}};
    }
    // What the editor's save writes (LabelEditor::save), in its order.
    std::vector<fs::path> files;
    const bool cloud_again = !sequence && editor_->removed();  // only in a window, which writes the cloud over its own file
    if (cloud_again) {
        const std::string path = document.path();
        const auto format = io::format_of_extension(path);
        const bool inside = format == io::Format::Pcd || format == io::Format::Ply || format == io::Format::Xyz || format == io::Format::Las;
        std::error_code ec;
        files.push_back(path);
        if (!inside || fs::is_regular_file(path + ".labels.npz", ec)) files.push_back(path + ".labels.npz");
    } else if (sequence) {
        for (const auto index : editor_->dirty_frames()) {
            const Frame& frame = document.frame(index);
            if (frame.label_state != frame.saved_labels) files.push_back(sequence->label_path(index));
            if (frame.box_state != frame.saved_boxes) files.push_back(sequence->box_path(index));
        }
        files.push_back(sequence->class_file());
    } else {
        std::error_code ec;
        const std::string path = document.path();
        files.push_back(path + ".labels.npz");
        if (!document.frame(0).boxes.empty() || fs::is_regular_file(path + ".boxes.json", ec)) files.push_back(path + ".boxes.json");
        files.push_back(path + ".labels.yaml");
    }
    const fs::path journal_file = work_folder() / "mcp_journal.jsonl";
    if (journal_.size() > journal_saved_) files.push_back(journal_file);
    for (const auto& file : files) check_target(file);
    const std::string word = state_word("save");
    if (!arguments.contains("confirm")) {
        json names = json::array();
        const fs::path work = work_folder();
        for (std::size_t k = 0; k < std::min(files.size(), limits_.list); ++k) names.push_back(data(files[k].lexically_relative(work).string()));
        json out = {{"written", false},
                    {"would_write", {{"count", files.size()}, {"truncated", files.size() > limits_.list}, {"items", std::move(names)}}},
                    {"into", data(work.filename().string())},
                    {"unsaved_changes", editor_->dirty()},
                    {"suggestions_that_become_labels", editor_->suggestions()},
                    {"confirm", word}};
        if (cloud_again)
            out["cloud_written_over"] = {{"points_left", editor_->points_left()}, {"points_deleted", editor_->removed()},
                                         {"note", "the cloud file itself is written again without the deleted points; the window keeps a copy of it first when the user keeps backups"}};
        return out;
    }
    if (arguments["confirm"].get<std::string>() != word)
        throw Refused{"invalid_argument", "that word does not confirm this save: the document changed since, or it is not the word a call without 'confirm' gave"};
    if (by_window) {  // a window saves in its own way: its copies, its questions
        if (!save_document()) throw Refused{"failed", "the window did not save: the user may have declined"};
    } else {
        editor_->save();
    }
    if (journal_.size() > journal_saved_) {  // what was done through here, kept with what it made
        const std::string stamp = utc(std::chrono::system_clock::now());
        std::ofstream out(journal_file, std::ios::app);
        for (; journal_saved_ < journal_.size(); ++journal_saved_) {
            json entry = journal_[journal_saved_];
            entry["saved"] = stamp;
            out << entry.dump(-1, ' ', false, json::error_handler_t::replace) << "\n";
        }
        // and what it took until here: every call, looking ones too, for whoever measures labeling through these tools
        const Session all = session();
        out << json{{"source", "mcp"}, {"summary", {{"calls", all.calls}, {"failed", all.failed}, {"changing_calls", journal_.size()}, {"tool_seconds", all.tool_seconds},
                                                     {"seconds_since_first_call", all.seconds_since_first_call}}}, {"saved", stamp}}.dump() << "\n";
    }
    return {{"written", true}, {"files", files.size()}, {"unsaved_changes", editor_->dirty()}};
}

json Commands::export_to(const json& arguments) {
    Document& document = need_document();
    if (!options_.writes) throw Refused{"not_allowed", "nothing is written here"};
    const std::string text = arguments["folder"].get<std::string>();
    if (text.find('\0') != std::string::npos || !fs::path(text).is_absolute()) throw Refused{"invalid_argument", "the folder must be given by its absolute path"};
    std::error_code ec;
    const fs::path work = fs::weakly_canonical(work_folder(), ec);
    if (ec || !inside(work)) throw Refused{"not_allowed", "the work folder lies outside the folders this program may write to"};
    const fs::path folder = fs::weakly_canonical(fs::path(text), ec);  // links resolved as far as the path exists
    if (ec || folder == work || !below(work, folder)) throw Refused{"not_allowed", "exports go into a folder of their own below the document's work folder"};
    if (const auto* sequence = document.sequence()) {
        const fs::path scans = fs::weakly_canonical(sequence->scan_folder(), ec);
        if (!ec && below(scans, folder)) throw Refused{"not_allowed", "that is the folder of the scans themselves: nothing is written there"};
    }
    if (fs::exists(folder, ec) && (!fs::is_directory(folder, ec) || !fs::is_empty(folder, ec)))
        throw Refused{"not_allowed", "the folder exists and is not empty: nothing is written over"};
    exporting::Wanted wanted;
    wanted.semantic = wanted.kitti = wanted.tracking = wanted.tracklets = wanted.nuscenes = wanted.pcdet = false;
    std::string formats;
    for (const auto& one : arguments["formats"]) {
        const std::string name = one.get<std::string>();
        (name == "semantic" ? wanted.semantic : name == "kitti" ? wanted.kitti : name == "tracking" ? wanted.tracking : name == "tracklets" ? wanted.tracklets : name == "nuscenes" ? wanted.nuscenes : wanted.pcdet) = true;
        formats += name + ",";
    }
    wanted.pending = arguments.value("suggestions_too", false);
    const std::string word = state_word("export " + folder.string() + " " + formats + (wanted.pending ? "+" : ""));
    if (!arguments.contains("confirm"))
        return {{"written", false}, {"would_write_into", data(folder.lexically_relative(work).string())}, {"frames", document.size()}, {"formats", arguments["formats"]},
                {"suggested_points", editor_->suggestions()}, {"suggestions_too", wanted.pending}, {"confirm", word}};
    if (arguments["confirm"].get<std::string>() != word)
        throw Refused{"invalid_argument", "that word does not confirm this export: the document or the request changed since"};
    if (document.sequence())
        for (std::size_t index = 0; index < document.size(); ++index) check_frame(index);  // every frame is read
    const auto summary = editor_->export_to(folder, wanted, 0.6, progress);
    return {{"written", true}, {"frames", summary.frames}, {"boxes", summary.boxes}, {"points_left_out", summary.points_left_out}, {"boxes_left_out", summary.boxes_left_out},
            {"classes_renamed", summary.renamed.size()}};
}

}  // namespace mapbarber::session
