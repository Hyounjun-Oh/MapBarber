// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The command that lets a model see: a picture of the frames looked at, drawn here without any graphics library, so
// that it is the same with and without a window (session/commands.hpp). Offered only where pictures were allowed:
// a picture tells far more of the data than counts do.
#include <Eigen/Geometry>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <limits>

#include "commands_detail.hpp"
#include "mapbarber/io/image.hpp"
#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/view/camera.hpp"

namespace mapbarber::session {

using json = nlohmann::ordered_json;
using namespace detail;

namespace {

using Rgb = std::array<std::uint8_t, 3>;
constexpr Rgb kBackground{24, 26, 32}, kUnlabeled{150, 154, 160}, kSelected{255, 235, 59};

struct Canvas {
    std::size_t width, height;
    std::vector<std::uint8_t> rgb;
    std::vector<float> depth;
    Canvas(std::size_t w, std::size_t h) : width(w), height(h), rgb(3 * w * h), depth(w * h, std::numeric_limits<float>::infinity()) {
        for (std::size_t k = 0; k < w * h; ++k) std::copy(kBackground.begin(), kBackground.end(), rgb.begin() + static_cast<std::ptrdiff_t>(3 * k));
    }
    void put(long x, long y, const Rgb& colour) {
        if (x < 0 || y < 0 || x >= static_cast<long>(width) || y >= static_cast<long>(height)) return;
        std::copy(colour.begin(), colour.end(), rgb.begin() + static_cast<std::ptrdiff_t>(3 * (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x))));
    }
    bool dot(double x, double y, float far, int size, const Rgb& colour) {  // the nearest point wins a pixel
        const long left = std::lround(x) - size / 2, top = std::lround(y) - size / 2;
        bool drawn = false;
        for (long v = top; v < top + size; ++v)
            for (long u = left; u < left + size; ++u) {
                if (u < 0 || v < 0 || u >= static_cast<long>(width) || v >= static_cast<long>(height)) continue;
                float& held = depth[static_cast<std::size_t>(v) * width + static_cast<std::size_t>(u)];
                if (far >= held) continue;
                held = far, put(u, v, colour), drawn = true;
            }
        return drawn;
    }
    void line(Eigen::Vector2d a, Eigen::Vector2d b, const Rgb& colour) {
        const double bound = 4.0 * static_cast<double>(width + height);
        if (!a.allFinite() || !b.allFinite() || a.cwiseAbs().maxCoeff() > bound || b.cwiseAbs().maxCoeff() > bound) return;
        const int steps = std::max(1, static_cast<int>(std::ceil((b - a).cwiseAbs().maxCoeff())));
        for (int k = 0; k <= steps; ++k) {
            const Eigen::Vector2d at = a + (b - a) * (static_cast<double>(k) / steps);
            put(std::lround(at[0]), std::lround(at[1]), colour);
        }
    }
};

std::string png(const Canvas& canvas) { return io::png_file(canvas.width, canvas.height, canvas.rgb); }

Rgb ramp(double t) {  // blue, green, yellow, red
    t = std::clamp(t, 0.0, 1.0);
    static const std::array<std::array<double, 3>, 4> stops{{{40, 90, 230}, {40, 200, 120}, {240, 220, 60}, {235, 60, 50}}};
    const double at = t * 3.0;
    const std::size_t k = std::min<std::size_t>(2, static_cast<std::size_t>(at));
    Rgb out{};
    for (std::size_t c = 0; c < 3; ++c) out[c] = static_cast<std::uint8_t>(std::lround(stops[k][c] + (stops[k + 1][c] - stops[k][c]) * (at - static_cast<double>(k))));
    return out;
}

Rgb of_object(std::uint32_t object) {  // a colour of its own for every object, never a dark one
    std::uint32_t h = object * 2654435761u;
    return {static_cast<std::uint8_t>(90 + (h & 0xFF) * 165 / 255), static_cast<std::uint8_t>(90 + ((h >> 8) & 0xFF) * 165 / 255), static_cast<std::uint8_t>(90 + ((h >> 16) & 0xFF) * 165 / 255)};
}

Eigen::Vector3d point_of(const json& value) { return {value[0].get<double>(), value[1].get<double>(), value[2].get<double>()}; }

}  // namespace

std::string Commands::take_picture() noexcept { return std::exchange(picture_, {}); }

json Commands::picture(const json& arguments) {
    Document& document = need_document();
    if (!options_.pictures) throw Refused{"not_allowed", "pictures are not given here"};
    const std::size_t width = arguments.value("width", std::size_t{768}), height = arguments.value("height", std::size_t{576});
    const int size = arguments.value("point_size", 2);
    const std::string colour = arguments.value("colour", "class"), named = arguments.value("view", "top");
    const auto& shown = editor_->shown();

    // What part of the world: all that is looked at, or a cube around a place.
    view::Bounds all, region;
    for (const auto index : shown) {
        const Frame& frame = document.frame(index);
        if (!frame.bounds.empty()) all.add(frame.bounds.carried(frame.pose));
    }
    if (all.empty()) throw Refused{"failed", "there are no points to draw"};
    const bool cut = arguments.contains("centre") || arguments.contains("span");
    if (cut) {
        if (!arguments.contains("centre") || !arguments.contains("span")) throw Refused{"invalid_argument", "a part of the scene needs both 'centre' and 'span'"};
        const Eigen::Vector3d centre = point_of(arguments["centre"]);
        const double half = arguments["span"].get<double>() / 2;
        region.add(centre - Eigen::Vector3d::Constant(half)), region.add(centre + Eigen::Vector3d::Constant(half));
    } else {
        region = all;
    }
    view::Camera camera;
    const double aspect = static_cast<double>(width) / static_cast<double>(height);
    if (arguments.contains("eye") || arguments.contains("focus")) {
        if (!arguments.contains("eye") || !arguments.contains("focus")) throw Refused{"invalid_argument", "a camera needs both 'eye' and 'focus'"};
        const Eigen::Vector3d eye = point_of(arguments["eye"]), focus = point_of(arguments["focus"]), up = arguments.contains("up") ? point_of(arguments["up"]) : Eigen::Vector3d(0, 0, 1);
        if ((eye - focus).norm() < 1e-9 || up.norm() < 1e-9 || (eye - focus).normalized().cross(up.normalized()).norm() < 1e-9)
            throw Refused{"invalid_argument", "the camera must stand apart from what it looks at, and 'up' must not point along its view"};
        camera.place(eye, focus, up);
    } else {
        const bool top = named == "top";
        const Eigen::Vector3d direction = top ? Eigen::Vector3d(0, 0, 1) : named == "front" ? Eigen::Vector3d(0, -1, 0) : named == "side" ? Eigen::Vector3d(1, 0, 0) : Eigen::Vector3d(1, -1, 0.8);
        camera.look_from(direction, top ? Eigen::Vector3d(0, 1, 0) : Eigen::Vector3d(0, 0, 1), region, aspect);
    }

    const auto [low, high] = document.height_range(shown);
    const auto [dim, bright] = colour == "intensity" ? document.intensity_range(shown) : std::pair<double, double>{0, 1};
    const labels::ClassList& classes = document.classes();
    Canvas canvas(width, height);
    const Eigen::Vector3d eye = camera.eye(), forward = camera.forward();
    // 3D boxes as their edges, below the points: a scanner sees the sides of things, which is where the edges run
    std::size_t boxes = 0;
    if (arguments.value("boxes", true))
        for (const auto index : shown)
            for (std::size_t b = 0; b < document.frame(index).boxes.size(); ++b) {
                const labels::Box box = editor_->world_box(index, b);
                if (editor_->hidden.count(static_cast<std::uint16_t>(box.cls))) continue;
                const auto own = classes.rgb(box.cls);
                const Rgb edge{static_cast<std::uint8_t>((own[0] + 255) / 2), static_cast<std::uint8_t>((own[1] + 255) / 2), static_cast<std::uint8_t>((own[2] + 255) / 2)};
                const auto corners = labels::corners(box);
                std::array<std::optional<Eigen::Vector2d>, 8> on;
                for (std::size_t c = 0; c < 8; ++c) {
                    const Eigen::Vector3d corner(corners[c][0], corners[c][1], corners[c][2]);
                    if ((corner - eye).dot(forward) > 1e-6) on[c] = camera.project(corner, static_cast<double>(width), static_cast<double>(height));
                }
                // labels::corners goes round the bottom, then round the top
                static constexpr int kEdges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
                bool any = false;
                for (const auto& [i, j] : kEdges)
                    if (on[static_cast<std::size_t>(i)] && on[static_cast<std::size_t>(j)])
                        canvas.line(*on[static_cast<std::size_t>(i)], *on[static_cast<std::size_t>(j)], edge), any = true;
                boxes += any;
            }
    std::size_t drawn = 0, selected = 0, suggested = 0;
    const bool clipped = !editor_->clip().everything();
    std::map<std::uint16_t, std::size_t> seen;  // points of each class in the picture
    for (std::size_t k = 0; k < shown.size(); ++k) {
        if (progress) progress(k, shown.size());
        const Frame& frame = document.frame(shown[k]);
        const auto points = frame.points();
        for (std::size_t p = 0; p < points.size(); ++p) {
            const std::uint16_t cls = frame.cls(p);
            if (frame.gone(p) || editor_->hidden.count(cls)) continue;
            const Eigen::Vector3d world = frame.world(p);
            if (clipped && !editor_->clip().keeps(world)) continue;  // what the clip hides is not drawn
            if (!world.allFinite() || (cut && ((world.array() < region.low.array()).any() || (world.array() > region.high.array()).any()))) continue;
            const double far = (world - eye).dot(forward);
            const auto at = far > 1e-6 ? camera.project(world, static_cast<double>(width), static_cast<double>(height)) : std::nullopt;
            if (!at || (*at)[0] < -2 || (*at)[1] < -2 || (*at)[0] > static_cast<double>(width) + 2 || (*at)[1] > static_cast<double>(height) + 2) continue;
            Rgb shade;
            if (frame.chosen(p)) {
                shade = kSelected, ++selected;
            } else if (colour == "height") {
                shade = ramp(high > low ? (world[2] - low) / (high - low) : 0.5);
            } else if (colour == "intensity") {
                const auto v = static_cast<std::uint8_t>(std::lround(50 + 205 * std::clamp(bright > dim ? (points[p].intensity - dim) / (bright - dim) : 0.5, 0.0, 1.0)));
                shade = {v, v, v};
            } else if (colour == "object") {
                shade = frame.object(p) ? of_object(frame.object(p)) : kUnlabeled;
            } else if (cls == 0) {
                shade = kUnlabeled;
            } else {
                const auto own = classes.rgb(cls);
                const bool pale = frame.suggested(p);  // a suggestion: paler than a label
                for (std::size_t c = 0; c < 3; ++c) shade[c] = static_cast<std::uint8_t>(pale ? (own[c] + 2 * 235) / 3 : own[c]);
                suggested += pale;
            }
            if (canvas.dot((*at)[0], (*at)[1], static_cast<float>(far), size, shade)) ++drawn, ++seen[cls];
        }
    }
    picture_ = png(canvas);
    if (picture_.size() > limits_.picture_bytes) {
        picture_.clear();
        throw Refused{"too_large", "the picture would be too large: ask for a smaller one"};
    }
    json out = {{"picture", "attached to this answer as an image (PNG)"}, {"width", width}, {"height", height}, {"points_in_picture", drawn}, {"boxes_in_picture", boxes},
                {"colour", colour}};
    // With this camera, `select` by rectangle chooses points by their pixels in this very picture (x to the right, y downwards).
    out["camera"] = {{"eye", triple(camera.eye())}, {"focus", triple(camera.focus())}, {"up", triple(camera.up())}, {"width", width}, {"height", height}};
    json legend = json::object();
    legend["background"] = "dark", legend["selected_points"] = {{"colour", "yellow"}, {"points", selected}};
    if (colour == "class") {
        json rows = json::array();
        for (const auto& [number, count] : seen) {
            if (rows.size() >= limits_.list) break;
            if (number == 0) {
                rows.push_back({{"class", 0}, {"name", "no label"}, {"rgb", kUnlabeled}, {"points", count}});
            } else {
                const auto own = classes.rgb(number);
                rows.push_back({{"class", number}, {"name", data(classes.name(number))}, {"rgb", {own[0], own[1], own[2]}}, {"points", count}});
            }
        }
        legend["classes"] = std::move(rows), legend["suggestions"] = {{"colour", "the class colour, paler"}, {"points", suggested}};
    } else if (colour == "height") {
        legend["height"] = {{"low", low}, {"high", high}, {"colours", "blue (low), green, yellow, red (high)"}};
    } else if (colour == "intensity") {
        legend["intensity"] = {{"low", dim}, {"high", bright}, {"colours", "dark (low) to white (high)"}};
    } else {
        legend["objects"] = "one colour an object; grey: no object";
    }
    out["legend"] = std::move(legend);
    return out;
}

}  // namespace mapbarber::session
