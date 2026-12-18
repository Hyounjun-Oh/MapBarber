// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Photos taken with the scan (tool `photos`, and `select` by "photo"): colour pictures with the pose and lens of the
// camera that took each, and depth pictures that tell what that camera saw first. Which photos show a place, a part
// of a photo with the points drawn on it, and the points under a region of a photo - only those the camera saw.
#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <regex>

#include "commands_detail.hpp"
#include "mapbarber/frames/calibration.hpp"
#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/io/image.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/document.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;
using namespace detail;

namespace {

constexpr std::size_t kMostPhotos = 1'000'000, kDepthsKept = 24;
const std::array<std::uint8_t, 3> kChosen{255, 235, 59}, kRing{255, 0, 255};

Eigen::Vector3d point_of(const json& value) { return {value[0].get<double>(), value[1].get<double>(), value[2].get<double>()}; }

const json& need(const json& arguments, const char* name, const char* for_what) {
    if (!arguments.contains(name)) throw Refused{"invalid_argument", std::string("the argument '") + name + "' is missing (" + for_what + ")"};
    return arguments[name];
}

// A file name with one whole number in it, printf's way (%d or %06d): no other %, no way up, not absolute.
bool plain_pattern(const std::string& text) {
    static const std::regex form("^[A-Za-z0-9_./-]*%0?[1-9]?d[A-Za-z0-9_./-]*$");
    return text.size() <= 256 && std::regex_match(text, form) && text.find("..") == std::string::npos && text.front() != '/';
}

std::string named(const std::string& pattern, std::size_t number) {
    char out[512];
    std::snprintf(out, sizeof out, pattern.c_str(), static_cast<int>(number));
    return out;
}

// The pixel (x right, y down) a point of the world falls on in a photo, and how far ahead of the camera it lies.
struct OnPhoto {
    double u, v, z;
};
std::optional<OnPhoto> on_colour(const PhotoSet& set, std::size_t frame, const Eigen::Vector3d& world, const Eigen::Matrix4d& inverse) {
    const Eigen::Vector3d c = inverse.block<3, 3>(0, 0) * world + inverse.block<3, 1>(0, 3);
    if (c[2] <= 0.05) return std::nullopt;
    const double x = c[0] / c[2], y = c[1] / c[2], r2 = x * x + y * y;
    const auto& d = set.distortion;
    const double radial = 1 + d[0] * r2 + d[1] * r2 * r2 + d[4] * r2 * r2 * r2;
    const double xd = x * radial + 2 * d[2] * x * y + d[3] * (r2 + 2 * x * x), yd = y * radial + d[2] * (r2 + 2 * y * y) + 2 * d[3] * x * y;
    const Eigen::Matrix3d& K = set.K(frame);
    return OnPhoto{K(0, 0) * xd + K(0, 2), K(1, 1) * yd + K(1, 2), c[2]};
}

bool inside_outline(const std::vector<Eigen::Vector2d>& corners, double u, double v) {  // even-odd
    bool in = false;
    for (std::size_t k = 0, last = corners.size() - 1; k < corners.size(); last = k++) {
        const auto& a = corners[k];
        const auto& b = corners[last];
        if ((a[1] > v) != (b[1] > v) && u < (b[0] - a[0]) * (v - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

enum class Seen { Yes, No, Unknown };

}  // namespace

const PhotoSet& Commands::need_photos() const {
    if (!photos_) throw Refused{"invalid_argument", "no photos are open: use `photos` with action open first"};
    return *photos_;
}

namespace {

// The depth picture of a photo, read once and kept for a while.
std::shared_ptr<const std::vector<std::uint16_t>> depth_of(const PhotoSet& set, std::size_t frame, const std::function<void(const fs::path&)>& check) {
    if (const auto it = set.depths.find(frame); it != set.depths.end()) return it->second;
    const fs::path path = set.folder / named(set.depth, frame);
    check(path);
    io::Image image = io::read_image(path);
    if (image.depth.empty() || image.width != set.depth_width || image.height != set.depth_height) throw Refused{"failed", "a depth picture is not a 16-bit grey picture of the size the others have"};
    auto kept = std::make_shared<const std::vector<std::uint16_t>>(std::move(image.depth));
    set.depths[frame] = kept, set.depth_order.push_back(frame);
    if (set.depth_order.size() > kDepthsKept) set.depths.erase(set.depth_order.front()), set.depth_order.erase(set.depth_order.begin());
    return kept;
}

// Whether the camera of a photo saw this point first: its depth picture, within a pixel, meets it within 3 cm and 1.5 %
// of the distance.
Seen seen(const PhotoSet& set, std::size_t, const Eigen::Vector3d& world, const std::vector<std::uint16_t>* depth, const Eigen::Matrix4d& inverse_depth) {
    if (!depth) return Seen::Unknown;
    const Eigen::Vector3d c = inverse_depth.block<3, 3>(0, 0) * world + inverse_depth.block<3, 1>(0, 3);
    if (c[2] <= 0.05) return Seen::No;
    const double u = set.depth_K(0, 0) * c[0] / c[2] + set.depth_K(0, 2), v = set.depth_K(1, 1) * c[1] / c[2] + set.depth_K(1, 2);
    const long x = std::lround(u), y = std::lround(v);
    if (x < 1 || y < 1 || x + 1 >= static_cast<long>(set.depth_width) || y + 1 >= static_cast<long>(set.depth_height)) return Seen::Unknown;
    const double tolerance = 0.03 + 0.015 * c[2];
    bool any = false;
    for (long dy = -1; dy <= 1; ++dy)
        for (long dx = -1; dx <= 1; ++dx) {
            const std::uint16_t raw = (*depth)[static_cast<std::size_t>(y + dy) * set.depth_width + static_cast<std::size_t>(x + dx)];
            if (!raw) continue;
            any = true;
            if (std::abs(raw * set.depth_scale - c[2]) < tolerance) return Seen::Yes;
        }
    return any ? Seen::No : Seen::Unknown;
}

// The photos a KITTI dataset keeps with its frames: camera 2's of each frame, with that frame's calibration. Photo k
// was taken with frame k and shows its points only.
std::unique_ptr<PhotoSet> dataset_photos(const Document& document, const std::function<void(const fs::path&)>& check) {
    const frames::Sequence* sequence = document.sequence();
    const auto layout = sequence ? sequence->layout() : frames::Layout::Folder;
    if (!sequence || (layout != frames::Layout::KittiObject && layout != frames::Layout::KittiTracking && layout != frames::Layout::KittiRaw))
        throw Refused{"invalid_argument", "give folder and color: only KITTI object, tracking and raw documents bring photos of their own"};
    if (document.size() > kMostPhotos) throw Refused{"too_large", "too many frames for their photos"};
    auto set = std::make_unique<PhotoSet>();
    set->own_frame = true;
    std::size_t found = 0;
    for (std::size_t index = 0; index < document.size(); ++index) {
        const auto path = sequence->image_path(index);
        const auto size = sequence->image_size(index);
        const frames::KittiCalibration calib = sequence->kitti_calibration(index);
        Eigen::Matrix3d K = calib.P[2].leftCols<3>();
        Eigen::Matrix4d camera = Eigen::Matrix4d::Identity();  // LiDAR -> camera 2: the rectified frame moved by P2's offset
        const bool usable = path && size && (*size)[0] > 0 && (*size)[1] > 0 && frames::has_camera(calib) && K(0, 0) > 0 && K(1, 1) > 0;
        if (usable) {
            if (path) check(*path);
            camera.block<3, 1>(0, 3) = K.inverse() * calib.P[2].col(3);
            camera = camera * frames::rectified(calib);
            ++found;
        } else {
            K = Eigen::Matrix3d::Identity();
        }
        set->files.push_back(path.value_or(fs::path{}));
        set->lenses.push_back(K);
        set->sizes.push_back(usable ? std::array<std::size_t, 2>{static_cast<std::size_t>((*size)[0]), static_cast<std::size_t>((*size)[1])} : std::array<std::size_t, 2>{0, 0});
        set->color_poses.push_back(document.pose(index) * camera.inverse());
    }
    if (!found) throw Refused{"not_found", "this document's frames have no photos with a camera calibration (KITTI: image_2/ and calib/)"};
    set->folder = sequence->folder();
    set->color_width = set->sizes.front()[0], set->color_height = set->sizes.front()[1];
    return set;
}

}  // namespace

json Commands::photos(const json& arguments) {
    if (!options_.pictures) throw Refused{"not_allowed", "photos are not shown here"};
    const std::string action = arguments["action"].get<std::string>();
    const auto check = [this](const fs::path& path) { check_link(path); };
    if (action == "open" && !arguments.contains("folder")) {
        need_document();
        photos_ = dataset_photos(*document_, check);
        std::size_t usable = 0;
        for (const auto& size : photos_->sizes) usable += size[0] > 0;
        return {{"photos", photos_->size()}, {"with_a_photo", usable}, {"one_a_frame", true},
                {"colour", {{"width", photos_->color_width}, {"height", photos_->color_height}}}, {"depth", nullptr}, {"seen_checked", false},
                {"note", "photo k was taken with frame k and shows the points of that frame only; sizes and lenses may differ from photo to photo"}};
    }
    if (action == "open") {
        auto set = std::make_unique<PhotoSet>();
        set->folder = allowed(need(arguments, "folder", "open").get<std::string>());
        std::error_code ec;
        if (!fs::is_directory(set->folder, ec)) throw Refused{"invalid_argument", "the photos' folder is not a folder"};
        set->color = need(arguments, "color", "open").get<std::string>(), set->depth = arguments.value("depth", "");
        if (!plain_pattern(set->color) || (!set->depth.empty() && !plain_pattern(set->depth)))
            throw Refused{"invalid_argument", "a photo's file name must hold one number as %d or %06d, letters, digits and '_', '.', '/', '-' only, and no '..'"};
        set->depth_scale = arguments.value("depth_scale", 0.001);
        const std::string source = arguments.value("source", "meta.npz");
        static const std::regex plain("^[A-Za-z0-9_./-]+$");
        if (!std::regex_match(source, plain) || source.find("..") != std::string::npos || source.front() == '/')
            throw Refused{"invalid_argument", "the source must be a file in the photos' folder: letters, digits and '_', '.', '/', '-' only, and no '..'"};
        const fs::path arrays = set->folder / source;
        check_link(arrays);
        if (!fs::is_regular_file(arrays, ec))
            throw Refused{"not_found", "there is no file '" + source + "' in the photos' folder (source: the .npz with the camera matrices and poses)"};
        const auto array = [&](const char* key, const char* fallback) {
            const std::string name = arguments.value(key, fallback);
            try {
                return io::read_npz(arrays, name);
            } catch (const std::exception&) {
                throw Refused{"invalid_argument", std::string("the source holds no readable array for ") + key + " (give its name)"};
            }
        };
        const auto matrix = [&](const io::NpyArray& values, std::size_t at) {
            Eigen::Matrix4d out;
            for (std::size_t k = 0; k < 16; ++k) out(static_cast<Eigen::Index>(k / 4), static_cast<Eigen::Index>(k % 4)) = values.value(at * 16 + k);
            return out;
        };
        const auto poses = [&](const io::NpyArray& values) {
            if (values.shape.size() != 3 || values.shape[1] != 4 || values.shape[2] != 4 || !values.shape[0] || values.shape[0] > kMostPhotos)
                throw Refused{"invalid_argument", "camera poses must be an array of 4 x 4 matrices"};
            std::vector<Eigen::Matrix4d> out(values.shape[0]);
            for (std::size_t f = 0; f < out.size(); ++f)
                if (!(out[f] = matrix(values, f)).allFinite()) throw Refused{"invalid_argument", "a camera pose is not a number"};
            return out;
        };
        const auto lens = [&](const io::NpyArray& values) {
            if (values.count() != 9) throw Refused{"invalid_argument", "a camera matrix must have 3 x 3 values"};
            Eigen::Matrix3d out;
            for (std::size_t k = 0; k < 9; ++k) out(static_cast<Eigen::Index>(k / 3), static_cast<Eigen::Index>(k % 3)) = values.value(k);
            if (!(out(0, 0) > 0 && out(1, 1) > 0)) throw Refused{"invalid_argument", "a camera matrix needs positive focal lengths"};
            return out;
        };
        set->color_poses = poses(array("color_poses", "T_W_C"));
        {
            // One camera matrix for every photo, or one 3 x 3 per photo (several cameras, as a car carries).
            const io::NpyArray cameras = array("color_K", "K_color");
            if (cameras.shape.size() == 3 && cameras.shape[1] == 3 && cameras.shape[2] == 3 && cameras.shape[0] > 1) {
                if (cameras.shape[0] != set->color_poses.size())
                    throw Refused{"invalid_argument", "there must be as many camera matrices as camera poses, or just one"};
                for (std::size_t f = 0; f < cameras.shape[0]; ++f) {
                    Eigen::Matrix3d m;
                    for (std::size_t k = 0; k < 9; ++k) m(static_cast<Eigen::Index>(k / 3), static_cast<Eigen::Index>(k % 3)) = cameras.value(f * 9 + k);
                    if (!(m(0, 0) > 0 && m(1, 1) > 0)) throw Refused{"invalid_argument", "a camera matrix needs positive focal lengths"};
                    set->lenses.push_back(m);
                }
                set->color_K = set->lenses.front();
            } else {
                set->color_K = lens(cameras);
            }
        }
        if (arguments.contains("color_distortion") || [&] { try { io::read_npz(arrays, "D_color"); return true; } catch (const std::exception&) { return false; } }()) {
            const auto d = array("color_distortion", "D_color");
            if (d.count() < 4 || d.count() > 5) throw Refused{"invalid_argument", "the lens distortion must be k1 k2 p1 p2 [k3]"};
            for (std::size_t k = 0; k < d.count(); ++k) set->distortion[k] = d.value(k);
        }
        const io::Image first = [&] {
            const fs::path path = set->folder / named(set->color, 0);
            check_link(path);
            try {
                return io::read_image(path);
            } catch (const std::exception&) {
                throw Refused{"failed", io::jpeg_supported() ? "the first colour photo cannot be read" : "the first colour photo cannot be read (this build reads PNG photos only)"};
            }
        }();
        if (first.rgb.empty()) throw Refused{"invalid_argument", "the colour photos are not colour pictures"};
        set->color_width = first.width, set->color_height = first.height;
        if (!set->depth.empty()) {
            set->depth_poses = arguments.contains("depth_poses") || [&] { try { io::read_npz(arrays, "T_W_D"); return true; } catch (const std::exception&) { return false; } }()
                                   ? poses(array("depth_poses", "T_W_D"))
                                   : set->color_poses;
            set->depth_K = arguments.contains("depth_K") || [&] { try { io::read_npz(arrays, "K_depth"); return true; } catch (const std::exception&) { return false; } }()
                               ? lens(array("depth_K", "K_depth"))
                               : set->color_K;
            if (set->depth_poses.size() != set->color_poses.size()) throw Refused{"invalid_argument", "there are not as many depth poses as colour poses"};
            const fs::path path = set->folder / named(set->depth, 0);
            check_link(path);
            io::Image depth;
            try {
                depth = io::read_image(path);
            } catch (const std::exception&) {
                throw Refused{"failed", "the first depth picture cannot be read"};
            }
            if (depth.depth.empty()) throw Refused{"invalid_argument", "the depth pictures are not 16-bit grey pictures"};
            set->depth_width = depth.width, set->depth_height = depth.height;
        }
        photos_ = std::move(set);
        return {{"photos", photos_->size()}, {"colour", {{"width", photos_->color_width}, {"height", photos_->color_height}}},
                {"depth", photos_->depth.empty() ? json(nullptr) : json{{"width", photos_->depth_width}, {"height", photos_->depth_height}}},
                {"seen_checked", !photos_->depth.empty()}};
    }
    const PhotoSet& set = need_photos();
    if (action == "info") {
        json out = {{"photos", set.size()}, {"colour", {{"width", set.color_width}, {"height", set.color_height}}}, {"seen_checked", !set.depth.empty()}};
        if (set.own_frame) out["one_a_frame"] = true;
        return out;
    }
    need_document();
    const double far = arguments.value("far", 6.0);
    const auto look = [&](std::size_t frame) {  // the camera's view of the world, and what its depth picture says
        struct View {
            Eigen::Matrix4d colour, depth;
            std::shared_ptr<const std::vector<std::uint16_t>> image;
        } view{set.color_poses[frame].inverse(), set.depth.empty() ? Eigen::Matrix4d(Eigen::Matrix4d::Identity()) : Eigen::Matrix4d(set.depth_poses[frame].inverse()), nullptr};
        if (!set.depth.empty()) view.image = depth_of(set, frame, check);
        return view;
    };
    if (action == "find") {  // which photos show a place, or the points chosen
        const std::size_t most = arguments.value("limit", std::size_t{4});
        constexpr std::size_t kAnyFrame = static_cast<std::size_t>(-1);
        std::vector<std::pair<std::size_t, Eigen::Vector3d>> all;  // frame of the point (any, for a place given), place
        if (arguments.contains("point")) {
            all.emplace_back(kAnyFrame, point_of(arguments["point"]));
        } else {
            const Points chosen = editor_->selection();
            const std::size_t total = count(chosen);
            if (!total) throw Refused{"invalid_argument", "give a point, or choose points first"};
            const std::size_t step = std::max<std::size_t>(1, total / 300);
            std::size_t k = 0;
            for (const auto& part : chosen)
                for (const auto p : part.ids)
                    if (k++ % step == 0) all.emplace_back(part.frame, document_->frame(part.frame).world(p));
        }
        const auto& shown = editor_->shown();
        const auto sample_of = [&](std::size_t f) {  // what a photo may show of the points asked about
            std::vector<Eigen::Vector3d> out;
            if (set.own_frame && std::find(shown.begin(), shown.end(), f) == shown.end()) return out;
            for (const auto& [frame, p] : all)
                if (frame == kAnyFrame || set.shows(f, frame)) out.push_back(p);
            return out;
        };
        const auto centre_of = [](const std::vector<Eigen::Vector3d>& points) {
            Eigen::Vector3d centre = Eigen::Vector3d::Zero();
            for (const auto& p : points) centre += p;
            return Eigen::Vector3d(centre / static_cast<double>(points.size()));
        };
        std::vector<std::pair<double, std::size_t>> order;  // nearer the middle of the picture, and not too far: first
        for (std::size_t f = 0; f < set.size(); ++f) {
            const auto sample = sample_of(f);
            if (sample.empty() || !set.width(f)) continue;
            const auto at = on_colour(set, f, centre_of(sample), set.color_poses[f].inverse());
            const double w = static_cast<double>(set.width(f)), h = static_cast<double>(set.height(f));
            if (!at || at->z > far || at->u < 10 || at->v < 10 || at->u > w - 10 || at->v > h - 10) continue;
            order.emplace_back(std::hypot(at->u / w - 0.5, at->v / h - 0.5) + 0.1 * at->z, f);
        }
        std::sort(order.begin(), order.end());
        json found = json::array();
        std::size_t looked = 0;
        std::vector<std::pair<std::size_t, json>> ranked;
        const bool one = all.size() == 1;
        for (const auto& [score, f] : order) {
            if (ranked.size() >= most && one) break;
            if (looked++ >= (one ? 60u : 30u)) break;
            const auto view = look(f);
            const auto sample = sample_of(f);
            std::size_t yes = 0, unknown = 0;
            for (const auto& p : sample) {
                const auto at = on_colour(set, f, p, view.colour);
                if (!at || at->u < 0 || at->v < 0 || at->u >= static_cast<double>(set.width(f)) || at->v >= static_cast<double>(set.height(f))) continue;
                const Seen s = seen(set, f, p, view.image.get(), view.depth);
                yes += s == Seen::Yes, unknown += s == Seen::Unknown;
            }
            if (!yes && !(set.depth.empty() && unknown)) continue;
            const auto at = on_colour(set, f, centre_of(sample), view.colour);
            json entry = {{"photo", f}, {"pixel", {std::round(at->u), std::round(at->v)}}, {"distance", std::round(at->z * 100.0) / 100.0}};
            if (!one) entry["points_seen"] = yes, entry["of_sampled"] = sample.size();
            else entry["seen"] = set.depth.empty() ? json("not checked: no depth pictures") : json(true);
            ranked.emplace_back(set.depth.empty() ? unknown : yes, std::move(entry));
        }
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t k = 0; k < std::min(most, ranked.size()); ++k) found.push_back(std::move(ranked[k].second));
        return {{"photos", std::move(found)}, {"looked_at", looked}};
    }
    // show: a part of one photo, the points drawn on it
    const std::size_t frame = need(arguments, "photo", "show").get<std::size_t>();
    if (frame >= set.size()) throw Refused{"invalid_argument", "there is no photo of that number"};
    const fs::path path = set.files.empty() ? set.folder / named(set.color, frame) : set.files[frame];
    if (!set.width(frame)) throw Refused{"not_found", "this frame has no photo"};
    check_link(path);
    io::Image photo;
    try {
        photo = io::read_image(path);
    } catch (const std::exception&) {
        throw Refused{"failed", "that photo cannot be read"};
    }
    const std::size_t photo_width = set.width(frame), photo_height = set.height(frame);
    if (photo.rgb.empty() || photo.width != photo_width || photo.height != photo_height) throw Refused{"failed", "that photo is not of the size the others have"};
    const auto view = look(frame);
    const std::string overlay = arguments.value("overlay", "selection");
    // what is drawn: the chosen points, or the labels of the points; only those the camera saw
    struct Dot {
        double u, v;
        std::array<std::uint8_t, 3> colour;
        bool full = true;  // a label; a suggestion is drawn as a checker of its colour
    };
    std::vector<Dot> dots;
    Eigen::Vector2d low(1e18, 1e18), high(-1e18, -1e18);
    const auto in_view = [&](const Eigen::Vector3d& p) -> std::optional<OnPhoto> {
        const auto at = on_colour(set, frame, p, view.colour);
        if (!at || at->z > far || at->u < 0 || at->v < 0 || at->u >= static_cast<double>(photo_width) || at->v >= static_cast<double>(photo_height)) return std::nullopt;
        return at;
    };
    const auto add = [&](const Eigen::Vector3d& p, const std::array<std::uint8_t, 3>& colour, bool full) {
        const auto at = in_view(p);
        if (!at || seen(set, frame, p, view.image.get(), view.depth) == Seen::No) return;
        dots.push_back({at->u, at->v, colour, full}), low = low.cwiseMin(Eigen::Vector2d(at->u, at->v)), high = high.cwiseMax(Eigen::Vector2d(at->u, at->v));
    };
    const Points chosen = editor_->selection();
    if (overlay == "selection") {
        const std::size_t total = count(chosen), step = std::max<std::size_t>(1, total / 200'000);
        std::size_t k = 0;
        for (const auto& part : chosen)
            for (const auto p : part.ids)
                if (k++ % step == 0 && set.shows(frame, part.frame)) add(document_->frame(part.frame).world(p), kChosen, true);
    } else if (overlay == "labels") {
        const Eigen::Vector3d eye = set.color_poses[frame].block<3, 1>(0, 3);
        const Points near = editor_->inside(eye - Eigen::Vector3d::Constant(far), eye + Eigen::Vector3d::Constant(far));
        std::vector<std::pair<std::size_t, std::uint32_t>> labeled;  // labeled points in the camera's view, before thinning them out
        for (const auto& part : near) {
            if (!set.shows(frame, part.frame)) continue;
            const Frame& f = document_->frame(part.frame);
            for (const auto p : part.ids)
                if (f.cls(p) && in_view(f.world(p))) labeled.emplace_back(part.frame, p);
        }
        const std::size_t step = std::max<std::size_t>(1, labeled.size() / 300'000);
        for (std::size_t k = 0; k < labeled.size(); k += step) {
            const Frame& f = document_->frame(labeled[k].first);
            const auto p = labeled[k].second;
            const auto rgb = document_->classes().rgb(f.cls(p));
            add(f.world(p), {static_cast<std::uint8_t>(rgb[0]), static_cast<std::uint8_t>(rgb[1]), static_cast<std::uint8_t>(rgb[2])}, !f.suggested(p));
        }
    }
    // the part shown: around the point given, around what was drawn, or all of it
    const double half = arguments.value("size", 200.0);
    double x0 = 0, y0 = 0, x1 = static_cast<double>(photo_width), y1 = static_cast<double>(photo_height);
    std::optional<OnPhoto> ring;
    if (arguments.contains("point")) {
        ring = on_colour(set, frame, point_of(arguments["point"]), view.colour);
        if (!ring) throw Refused{"invalid_argument", "that point lies behind the camera of this photo"};
        x0 = ring->u - half, x1 = ring->u + half, y0 = ring->v - half, y1 = ring->v + half;
    } else if (overlay == "selection" && !dots.empty()) {
        x0 = low[0] - 40, y0 = low[1] - 40, x1 = high[0] + 40, y1 = high[1] + 40;
    }
    x0 = std::clamp(x0, 0.0, static_cast<double>(photo_width) - 1), x1 = std::clamp(x1, x0 + 1, static_cast<double>(photo_width));
    y0 = std::clamp(y0, 0.0, static_cast<double>(photo_height) - 1), y1 = std::clamp(y1, y0 + 1, static_cast<double>(photo_height));
    const double largest = arguments.value("max_size", 768.0), scale = std::min(1.0, largest / std::max(x1 - x0, y1 - y0));
    const auto width = static_cast<std::size_t>(std::max(1.0, std::round((x1 - x0) * scale))), height = static_cast<std::size_t>(std::max(1.0, std::round((y1 - y0) * scale)));
    std::vector<std::uint8_t> rgb(3 * width * height);
    for (std::size_t y = 0; y < height; ++y)
        for (std::size_t x = 0; x < width; ++x) {
            const auto sx = std::min(photo_width - 1, static_cast<std::size_t>(x0 + (static_cast<double>(x) + 0.5) / scale));
            const auto sy = std::min(photo_height - 1, static_cast<std::size_t>(y0 + (static_cast<double>(y) + 0.5) / scale));
            std::copy_n(photo.rgb.data() + 3 * (sy * photo_width + sx), 3, rgb.data() + 3 * (y * width + x));
        }
    const auto put = [&](long x, long y, const std::array<std::uint8_t, 3>& colour) {
        if (x < 0 || y < 0 || x >= static_cast<long>(width) || y >= static_cast<long>(height)) return;
        std::copy(colour.begin(), colour.end(), rgb.begin() + static_cast<std::ptrdiff_t>(3 * (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x))));
    };
    // what is drawn lies over the photo, which stays seen through it: labels at `opacity`, suggestions at half of it
    const double opacity = arguments.value("opacity", 0.5);
    std::vector<std::int64_t> over(width * height, -1);  // which dot a pixel shows
    std::size_t drawn = 0;
    for (std::size_t k = 0; k < dots.size(); ++k) {
        const long x = std::lround((dots[k].u - x0) * scale), y = std::lround((dots[k].v - y0) * scale);
        if (x < 0 || y < 0 || x >= static_cast<long>(width) || y >= static_cast<long>(height)) continue;
        ++drawn;
        for (const auto& [dx, dy] : {std::pair{0L, 0L}, {1L, 0L}, {0L, 1L}, {1L, 1L}})
            if (x + dx < static_cast<long>(width) && y + dy < static_cast<long>(height))
                over[static_cast<std::size_t>(y + dy) * width + static_cast<std::size_t>(x + dx)] = static_cast<std::int64_t>(k);
    }
    for (std::size_t k = 0; k < over.size(); ++k) {
        if (over[k] < 0) continue;
        const auto& dot = dots[static_cast<std::size_t>(over[k])];
        const double a = dot.full ? opacity : opacity / 2;
        for (std::size_t c = 0; c < 3; ++c) rgb[3 * k + c] = static_cast<std::uint8_t>(std::lround((1 - a) * rgb[3 * k + c] + a * dot.colour[c]));
    }
    if (ring)
        for (int a = 0; a < 72; ++a)
            for (const double r : {9.0, 10.0})
                put(std::lround((ring->u - x0) * scale + r * std::cos(a * M_PI / 36)), std::lround((ring->v - y0) * scale + r * std::sin(a * M_PI / 36)), kRing);
    picture_ = io::png_file(width, height, rgb);
    if (picture_.size() > limits_.picture_bytes) picture_.clear(), throw Refused{"too_large", "the picture would be too large: ask for a smaller one (max_size)"};
    return {{"picture", "attached to this answer as an image (PNG)"}, {"photo", frame},
            {"part", {{"x0", std::round(x0)}, {"y0", std::round(y0)}, {"x1", std::round(x1)}, {"y1", std::round(y1)}}},
            {"scale", std::round(scale * 1000.0) / 1000.0}, {"width", width}, {"height", height}, {"points_drawn", drawn}, {"overlay", overlay},
            {"pixels", "a pixel (x, y) of this picture is (x0 + x / scale, y0 + y / scale) of the photo, the numbers `select` by photo takes"},
            {"legend", overlay == "selection" ? json("chosen points the camera saw: yellow") : overlay == "labels" ? json("labels in their class colours over the photo; suggestions fainter") : json(nullptr)}};
}

// The points under a region of a photo that its camera saw (select by "photo").
Points Commands::photo_points(const json& arguments) {
    const PhotoSet& set = need_photos();
    const std::size_t frame = need(arguments, "photo", "photo").get<std::size_t>();
    if (frame >= set.size()) throw Refused{"invalid_argument", "there is no photo of that number"};
    if (!set.width(frame)) throw Refused{"not_found", "this frame has no photo"};
    std::vector<Eigen::Vector2d> corners;
    if (arguments.contains("outline")) {
        for (const auto& corner : arguments["outline"]) corners.emplace_back(corner[0].get<double>(), corner[1].get<double>());
    } else {
        const auto a = need(arguments, "a", "photo"), b = need(arguments, "b", "photo");
        const double xa = a[0].get<double>(), ya = a[1].get<double>(), xb = b[0].get<double>(), yb = b[1].get<double>();
        corners = {{xa, ya}, {xb, ya}, {xb, yb}, {xa, yb}};
    }
    if (corners.size() < 3) throw Refused{"invalid_argument", "an outline needs three corners at least"};
    const double far = arguments.value("far", 6.0);
    const bool front = arguments.value("front_only", true);
    const Eigen::Matrix4d colour = set.color_poses[frame].inverse();
    const Eigen::Matrix4d depth = set.depth.empty() ? Eigen::Matrix4d(Eigen::Matrix4d::Identity()) : Eigen::Matrix4d(set.depth_poses[frame].inverse());
    const auto image = set.depth.empty() ? nullptr : depth_of(set, frame, [this](const fs::path& path) { check_link(path); });
    // only what lies in reach of the camera is looked at: a cube around it
    const Eigen::Vector3d eye = set.color_poses[frame].block<3, 1>(0, 3);
    const Points near = editor_->inside(eye - Eigen::Vector3d::Constant(far), eye + Eigen::Vector3d::Constant(far));
    // Without depth photos, what the camera saw is taken from the points themselves: the nearest point of each little
    // square of the photo hides what lies more than `tolerance` behind it (else a region takes every point along its
    // rays, through the object and on behind it).
    const bool buffer = front && set.depth.empty();
    constexpr double kCell = 4.0;  // pixels a square is wide
    const auto columns = static_cast<std::size_t>(std::ceil(static_cast<double>(set.width(frame)) / kCell)) + 2;
    const auto rows = static_cast<std::size_t>(std::ceil(static_cast<double>(set.height(frame)) / kCell)) + 2;
    std::vector<float> nearest(buffer ? columns * rows : 0, INFINITY);
    const auto square = [&](const OnPhoto& at) -> std::optional<std::size_t> {
        if (at.u < 0 || at.v < 0 || at.u >= static_cast<double>(set.width(frame)) || at.v >= static_cast<double>(set.height(frame))) return std::nullopt;
        return (static_cast<std::size_t>(at.v / kCell) + 1) * columns + static_cast<std::size_t>(at.u / kCell) + 1;
    };
    if (buffer)
        for (const auto& part : near) {
            if (!set.shows(frame, part.frame)) continue;
            const Frame& f = document_->frame(part.frame);
            for (const auto p : part.ids)
                if (const auto at = on_colour(set, frame, f.world(p), colour); at && at->z <= far)
                    if (const auto cell = square(*at)) nearest[*cell] = std::min(nearest[*cell], static_cast<float>(at->z));
        }
    const double tolerance = arguments.value("tolerance", 0.10);
    Points out;
    for (const auto& part : near) {
        if (!set.shows(frame, part.frame)) continue;
        const Frame& f = document_->frame(part.frame);
        std::vector<std::uint32_t> ids;
        for (const auto p : part.ids) {
            const Eigen::Vector3d world = f.world(p);
            const auto at = on_colour(set, frame, world, colour);
            if (!at || at->z > far || !inside_outline(corners, at->u, at->v)) continue;
            if (front && seen(set, frame, world, image.get(), depth) != Seen::Yes && !(set.depth.empty())) continue;
            if (buffer) {
                const auto cell = square(*at);
                if (!cell) continue;
                float front_most = INFINITY;
                for (const std::ptrdiff_t dy : {-1, 0, 1})
                    for (const std::ptrdiff_t dx : {-1, 0, 1})
                        front_most = std::min(front_most, nearest[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(*cell) + dy * static_cast<std::ptrdiff_t>(columns) + dx)]);
                if (at->z > front_most + tolerance) continue;
            }
            ids.push_back(p);
        }
        if (!ids.empty()) out.push_back({part.frame, std::move(ids)});
    }
    return out;
}

}  // namespace mapbarber::session
