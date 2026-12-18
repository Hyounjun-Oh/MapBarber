// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/session/voxel_editor.hpp"

#include <Eigen/Geometry>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/zip.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;
using maps::Cell;
using maps::cell_of;
using maps::ChunkId;
using maps::key_of;

namespace {
constexpr double kDegree = 3.14159265358979323846 / 180.0;
constexpr std::size_t kSelectionSteps = 64, kSmartLimit = 400'000;
constexpr std::uint32_t kSelectedFace = 1u << 16, kAddedFace = 1u << 17;

Keys unique_of(std::span<const std::int64_t> keys) {
    Keys out(keys.begin(), keys.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
// How far along a ray a box is entered, and through which axis; nothing when the ray misses it.
struct Entry {
    double at;
    int axis;
};
std::optional<Entry> enter(const view::Ray& ray, const Eigen::Vector3d& low, const Eigen::Vector3d& high) {
    Entry in{-INFINITY, 0};
    double out = INFINITY;
    for (int a = 0; a < 3; ++a) {
        const double d = std::abs(ray.direction[a]) < 1e-12 ? 1e-12 : ray.direction[a];
        const double t1 = (low[a] - ray.origin[a]) / d, t2 = (high[a] - ray.origin[a]) / d;
        if (std::min(t1, t2) > in.at) in = {std::min(t1, t2), a};
        out = std::min(out, std::max(t1, t2));
    }
    return out >= std::max(in.at, 0.0) ? std::optional(in) : std::nullopt;
}
fs::path beside(const fs::path& path, const char* suffix) { return path.string() + suffix; }
}  // namespace

// ---- documents

VoxelEditor::VoxelEditor(std::span<const std::int64_t> keys, double resolution) : resolution_(resolution), voxels_(keys), classes_("indoor") {
    if (!(resolution > 0)) throw std::runtime_error("the voxel size must be greater than zero");
    changes_.everything = changes_.classes = true;
}

VoxelEditor::VoxelEditor(std::span<const std::int64_t> keys, double resolution, maps::VoxelLabels labels, labels::ClassList classes) : VoxelEditor(keys, resolution) {
    labels_ = std::move(labels), classes_ = std::move(classes);
}

std::unique_ptr<VoxelEditor> VoxelEditor::open(const fs::path& path) {
    std::unique_ptr<VoxelEditor> out;
    if (io::detect(path) == io::Format::Npz) {
        const auto names = io::zip_names(path);
        const auto has = [&](const char* name) { return std::find(names.begin(), names.end(), std::string(name) + ".npy") != names.end(); };
        if (!has("resolution") || !has("centers")) throw std::runtime_error(path.string() + " is not a voxel archive");
        const double size = io::read_npz(path, "resolution").value(0);
        const auto centers = io::read_npz(path, "centers");
        std::vector<double> xyz(centers.count());
        for (std::size_t k = 0; k < xyz.size(); ++k) xyz[k] = centers.value(k);
        out = std::make_unique<VoxelEditor>(algo::voxelize(xyz, size), size);
    } else {
        auto file = maps::read_octree(path);
        out = std::make_unique<VoxelEditor>(file.occupied.span(), file.resolution);
        out->leaves_ = std::move(file.leaves);
    }
    out->path_ = path;
    out->read_labels_beside();
    return out;
}

void VoxelEditor::read_labels_beside() {
    std::error_code ec;
    if (const fs::path file = beside(path_, ".labels.npz"); fs::is_regular_file(file, ec)) {
        const auto names = io::zip_names(file);
        if (std::find(names.begin(), names.end(), "keys.npy") != names.end()) {  // else it holds labels of points
            const auto keys = io::read_npz(file, "keys"), cls = io::read_npz(file, "cls");
            if (keys.count() != cls.count() || keys.type != io::Scalar::I8) throw std::runtime_error(file.string() + " does not hold the labels of voxels");
            Keys wanted(keys.count());
            std::memcpy(wanted.data(), keys.data.data(), 8 * wanted.size());
            std::vector<std::uint16_t> numbers(cls.count());
            for (std::size_t k = 0; k < numbers.size(); ++k) numbers[k] = static_cast<std::uint16_t>(cls.value(k));
            labels_ = maps::VoxelLabels(std::move(wanted), numbers);
            for (const auto number : std::set<std::uint16_t>(numbers.begin(), numbers.end()))
                if (number && !classes_.contains(number)) classes_.set(number, "class " + std::to_string(number));
        }
    }
    for (const fs::path& file : {beside(path_, ".labels.yaml"), path_.parent_path() / "labels.yaml"})
        if (fs::is_regular_file(file, ec)) {
            classes_ = labels::ClassList::load(file);
            break;
        }
}

Eigen::Vector3d VoxelEditor::centre(std::int64_t key) const noexcept {
    const Cell c = cell_of(key);
    return {(c[0] + 0.5) * resolution_, (c[1] + 0.5) * resolution_, (c[2] + 0.5) * resolution_};
}

view::Bounds VoxelEditor::bounds() const {
    view::Bounds out;
    if (const auto limits = voxels_.bounds())
        for (const auto& [cell, up] : {std::pair{limits->first, 0}, {limits->second, 1}}) out.add(Eigen::Vector3d((cell[0] + up) * resolution_, (cell[1] + up) * resolution_, (cell[2] + up) * resolution_));
    return out;
}

void VoxelEditor::set_clip(const VoxelClip& clip) {
    if (clip == clip_) return;
    const VoxelClip before = std::exchange(clip_, clip);
    const double span = maps::kChunk * resolution_;
    for (const auto id : voxels_.chunks()) {  // chunks wholly shown before and after stay as they are drawn
        const Cell corner = maps::chunk_corner(id);
        const Eigen::Vector3d first = Eigen::Vector3d(corner[0] - 0.5, corner[1] - 0.5, corner[2] - 0.5) * resolution_, last = first + Eigen::Vector3d::Constant(span + resolution_);
        const auto was = before.side(first, last), now = clip_.side(first, last);
        if (was != now || now == VoxelClip::Side::Cross) changes_.chunks.insert(id);
    }
    if (selected_.empty()) return;
    Keys gone;
    for (const auto key : selected_.keys())
        if (!visible(key)) gone.push_back(key);
    selected_.remove(gone), touch(gone, false);
}

Keys VoxelEditor::visible_keys() const {
    Keys out = voxels_.keys();
    if (!clip_.everything()) std::erase_if(out, [&](std::int64_t key) { return !clip_.keeps(centre(key)); });
    return out;
}

std::size_t VoxelEditor::visible_count() const {
    if (clip_.everything()) return voxels_.size();
    std::size_t out = 0;
    for (const auto id : voxels_.chunks()) maps::KeySet::each(id, *voxels_.chunk(id), [&](std::int64_t key) { out += static_cast<std::size_t>(clip_.keeps(centre(key))); });
    return out;
}

// ---- picking

std::optional<VoxelEditor::Hit> VoxelEditor::pick(const view::Ray& ray) const {
    const double span = maps::kChunk * resolution_;
    std::vector<std::pair<double, ChunkId>> on_ray;
    for (const auto id : voxels_.chunks()) {
        const Cell corner = maps::chunk_corner(id);
        const Eigen::Vector3d low = Eigen::Vector3d(corner[0], corner[1], corner[2]) * resolution_;
        if (const auto in = enter(ray, low, low + Eigen::Vector3d::Constant(span))) on_ray.emplace_back(in->at, id);
    }
    std::sort(on_ray.begin(), on_ray.end());
    const bool all = clip_.everything();
    for (const auto& [entry, id] : on_ray) {  // walk through the cells of each chunk on the way
        const auto& chunk = *voxels_.chunk(id);
        const Cell corner = maps::chunk_corner(id);
        const Eigen::Vector3d start = ray.origin + ray.direction * std::max(entry, 0.0);
        Cell cell{};
        double next[3], step[3];
        for (int a = 0; a < 3; ++a) {
            const auto k = static_cast<std::size_t>(a);
            cell[k] = std::clamp(static_cast<std::int32_t>(std::floor(start[a] / resolution_)), corner[k], corner[k] + maps::kChunk - 1);
            const double d = ray.direction[a];
            step[a] = std::abs(d) < 1e-12 ? INFINITY : resolution_ / std::abs(d);
            next[a] = std::abs(d) < 1e-12 ? INFINITY : ((cell[k] + (d > 0 ? 1 : 0)) * resolution_ - ray.origin[a]) / d;
        }
        for (;;) {
            const std::int64_t key = key_of(cell);
            if (maps::KeySet::has(chunk, key) && (all || clip_.keeps(centre(key)))) {
                const Eigen::Vector3d middle = centre(key), half = Eigen::Vector3d::Constant(resolution_ / 2);
                if (const auto in = enter(ray, middle - half, middle + half)) return Hit{key, in->axis, ray.direction[in->axis] > 0 ? -1 : 1, in->at};
            }
            const int a = next[0] <= next[1] && next[0] <= next[2] ? 0 : next[1] <= next[2] ? 1 : 2;
            if (!std::isfinite(next[a])) break;
            auto& c = cell[static_cast<std::size_t>(a)];
            c += ray.direction[a] > 0 ? 1 : -1, next[a] += step[a];
            if (c < corner[static_cast<std::size_t>(a)] || c >= corner[static_cast<std::size_t>(a)] + maps::kChunk) break;
        }
    }
    return std::nullopt;
}

Keys VoxelEditor::target(const view::Ray& ray, int width, bool add, double plane) const {  // voxel_editor.target_cells
    const auto hit = pick(ray);
    Cell base{};
    std::size_t axis = 2;
    if (hit) {
        base = cell_of(hit->key), axis = static_cast<std::size_t>(hit->axis);
        if (add) base[axis] += hit->sign;
    } else {
        if (!add || std::abs(ray.direction[2]) < 1e-9) return {};
        const double distance = (plane - ray.origin[2]) / ray.direction[2];
        if (distance <= 0) return {};
        const Eigen::Vector3d at = ray.origin + distance * ray.direction;
        base = {static_cast<std::int32_t>(std::floor(std::clamp(at[0] / resolution_, -4e4, 4e4))), static_cast<std::int32_t>(std::floor(std::clamp(at[1] / resolution_, -4e4, 4e4))),
                static_cast<std::int32_t>(std::floor(plane / resolution_ + 1e-6))};
    }
    Keys out;
    const int first = -(width / 2);
    for (int i = first; i < first + width; ++i)
        for (int j = first; j < first + width; ++j)
            for (int k = add ? 0 : first; k < (add ? 1 : first + width); ++k) {
                Cell c = base;
                c[axis == 0 ? 1 : 0] += i, c[axis == 2 ? 1 : 2] += j, c[axis] += k;
                if (maps::in_range(c) && visible(key_of(c))) out.push_back(key_of(c));
            }
    return out;
}

Keys VoxelEditor::in_rectangle(const view::Camera& camera, double width, double height, Eigen::Vector2d a, Eigen::Vector2d b, bool front_only, double tolerance) const {
    const Eigen::Vector2d low = a.cwiseMin(b), high = a.cwiseMax(b);
    const Eigen::Matrix4d view = camera.view();
    const double f = height / 2 / std::tan(camera.angle * kDegree / 2);
    struct Seen { std::int64_t key; double x, y, depth; };
    const auto chunks = voxels_.chunks();
    std::vector<std::vector<Seen>> found(chunks.size());
    const bool all = clip_.everything();
    const auto count = static_cast<std::ptrdiff_t>(chunks.size());
#pragma omp parallel for schedule(dynamic)
    for (std::ptrdiff_t k = 0; k < count; ++k) {
        const auto id = chunks[static_cast<std::size_t>(k)];
        maps::KeySet::each(id, *voxels_.chunk(id), [&](std::int64_t key) {
            const Eigen::Vector3d middle = centre(key);
            const Eigen::Vector4d at = view * Eigen::Vector4d(middle[0], middle[1], middle[2], 1.0);
            const double depth = -at[2];
            if (!(depth > 1e-9)) return;
            const double x = width / 2 + at[0] / depth * f, y = height / 2 - at[1] / depth * f;
            if (x < low[0] || x > high[0] || y < low[1] || y > high[1] || (!all && !clip_.keeps(middle))) return;
            found[static_cast<std::size_t>(k)].push_back({key, x, height - y, depth});
        });
    }
    std::vector<Seen> hits;
    for (auto& part : found) hits.insert(hits.end(), part.begin(), part.end()), part = {};
    if (front_only && !hits.empty()) {
        // Only voxels close to the nearest one in each tile about as large as a voxel on screen: neighbours on one
        // surface never hide each other (scene.rectangle_hits).
        std::vector<double> depths;
        for (const auto& hit : hits) depths.push_back(hit.depth);
        const auto half = depths.begin() + static_cast<std::ptrdiff_t>(depths.size() / 2);
        std::nth_element(depths.begin(), half, depths.end());
        const double median = depths.size() % 2 ? *half : (*half + *std::max_element(depths.begin(), half)) / 2;
        const double tile = std::clamp(resolution_ / (std::max(median, 1e-6) * camera.pixel_angle(height)), 2.0, 64.0);
        const auto tile_of = [&](const Seen& hit) { return static_cast<std::int64_t>(std::floor(hit.x / tile)) * 100'000 + static_cast<std::int64_t>(std::floor(hit.y / tile)); };
        std::unordered_map<std::int64_t, double> nearest;
        for (const auto& hit : hits) {
            auto [at, fresh] = nearest.try_emplace(tile_of(hit), hit.depth);
            if (!fresh) at->second = std::min(at->second, hit.depth);
        }
        std::erase_if(hits, [&](const Seen& hit) { return hit.depth > nearest.find(tile_of(hit))->second + tolerance + resolution_; });
    }
    Keys out;
    out.reserve(hits.size());
    for (const auto& hit : hits) out.push_back(hit.key);
    return out;
}

Keys VoxelEditor::in_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) const {
    Keys out;
    const double span = maps::kChunk * resolution_;
    for (const auto id : voxels_.chunks()) {
        const Cell corner = maps::chunk_corner(id);
        const Eigen::Vector3d first = Eigen::Vector3d(corner[0], corner[1], corner[2]) * resolution_;
        if ((first.array() > high.array()).any() || ((first.array() + span) < low.array()).any()) continue;
        maps::KeySet::each(id, *voxels_.chunk(id), [&](std::int64_t key) {
            const Eigen::Vector3d middle = centre(key);
            if ((middle.array() >= low.array()).all() && (middle.array() <= high.array()).all() && visible(key)) out.push_back(key);
        });
    }
    return out;
}

namespace {
std::pair<Eigen::Array3d, Eigen::Array3d> cells_between(const Eigen::Vector3d& low, const Eigen::Vector3d& high, double size) {
    return {(low.array() / size - 0.5 - 1e-6).ceil(), (high.array() / size - 0.5 + 1e-6).floor()};
}
}  // namespace

double VoxelEditor::cells_in_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) const {
    const auto [first, last] = cells_between(low, high, resolution_);
    return (last - first + 1).max(0.0).prod();
}

VoxelEditor::Edited VoxelEditor::fill_box(const Eigen::Vector3d& low, const Eigen::Vector3d& high) {
    if (cells_in_box(low, high) > kMostFilled) throw std::runtime_error("the box holds more than 2,000,000 cells");
    const auto [from, to] = cells_between(low, high, resolution_);
    const Eigen::Array3i first = from.cast<int>(), last = to.cast<int>();
    Keys keys;
    for (int x = first[0]; x <= last[0]; ++x)
        for (int y = first[1]; y <= last[1]; ++y)
            for (int z = first[2]; z <= last[2]; ++z)
                if (const Cell c = {x, y, z}; maps::in_range(c) && visible(key_of(c))) keys.push_back(key_of(c));
    return edit(keys, {});
}

VoxelEditor::Found VoxelEditor::smart(std::int64_t clicked, const VoxelSmart& options) const {  // VoxelLabeling.smart_keys, _smart_cells
    Found out;
    const Eigen::Vector3d middle = centre(clicked);
    Keys keys = in_box(middle.array() - options.reach, middle.array() + options.reach);
    std::erase_if(keys, [&](std::int64_t key) { return (centre(key) - middle).squaredNorm() > options.reach * options.reach; });
    out.near = keys.size();
    using Why = SmartResult::Why;
    if (keys.empty()) return out.why = Why::Nothing, out;
    if (keys.size() > kSmartLimit) return out.why = Why::TooMany, out;
    std::sort(keys.begin(), keys.end());
    std::vector<double> xyz;
    std::vector<std::int64_t> cells;
    std::vector<bool> usable;
    std::size_t seed = 0;
    double nearest = INFINITY;
    for (std::size_t k = 0; k < keys.size(); ++k) {
        const Eigen::Vector3d at = centre(keys[k]);
        const Cell c = cell_of(keys[k]);
        for (std::size_t a = 0; a < 3; ++a) xyz.push_back(at[static_cast<int>(a)]), cells.push_back(c[a]);
        usable.push_back(!(labeling && protect) || !labels_.get(keys[k]));
        if (const double d = (at - middle).squaredNorm(); d < nearest) nearest = d, seed = k;
    }
    if (!usable[seed]) return out.why = Why::Protected, out;
    const double step = 1.8 * resolution_;
    const auto those = [&](auto wanted) {
        algo::Indices ids;
        for (std::size_t k = 0; k < keys.size(); ++k)
            if (wanted(k)) ids.push_back(static_cast<std::int64_t>(k));
        return ids;
    };
    const auto place = [](const algo::Indices& ids, std::size_t k) { return static_cast<std::size_t>(std::lower_bound(ids.begin(), ids.end(), static_cast<std::int64_t>(k)) - ids.begin()); };
    algo::Indices open = those([&](std::size_t k) { return usable[k]; }), low, found;
    if (options.mode == Smart::Object) {
        if (options.clearance > 0) {
            algo::GroundSettings ground;
            ground.cell = std::max(4 * resolution_, 0.5), ground.tolerance = options.clearance;
            try {
                const auto height = algo::height_above_ground(xyz, ground);
                const auto flat = [&](std::size_t k) { return std::isfinite(height[k]) && height[k] <= options.clearance; };
                const bool on_ground = flat(seed);
                open = those([&](std::size_t k) { return flat(k) == on_ground && usable[k]; });
                if (!on_ground) low = those([&](std::size_t k) { return flat(k) && usable[k] && height[k] > std::min(options.clearance / 3.0, resolution_ / 2.0); });
            } catch (const std::runtime_error&) {  // too few voxels to find a ground in
            }
        }
        std::vector<std::int64_t> local;
        for (const auto k : open) local.insert(local.end(), cells.begin() + 3 * k, cells.begin() + 3 * k + 3);
        for (const auto k : algo::connected(algo::gather(xyz, open), place(open, seed), step, options.stop_bends ? std::optional(options.bend) : std::nullopt, options.reach / 3.0, 12, local))
            found.push_back(open[static_cast<std::size_t>(k)]);
        found = algo::with_feet(xyz, std::move(found), std::move(low), step);
    } else {
        const auto local = algo::gather(xyz, open);
        for (const auto k : options.mode == Smart::Plane ? algo::plane_at(local, place(open, seed), 4 * resolution_, options.flatness) : algo::grow(local, place(open, seed), step, options.bend))
            found.push_back(open[static_cast<std::size_t>(k)]);
    }
    for (const auto k : found) out.keys.push_back(keys[static_cast<std::size_t>(k)]);
    return out;
}

// ---- selection

void VoxelEditor::touch(std::span<const std::int64_t> keys, bool neighbours) {
    for (const auto key : keys) {
        changes_.chunks.insert(maps::chunk_of(key));
        if (!neighbours) continue;
        const Cell c = cell_of(key);  // sides of voxels in the next chunk are covered or laid open
        for (std::size_t a = 0; a < 3; ++a) {
            const int at = c[a] & (maps::kChunk - 1);
            if (at != 0 && at != maps::kChunk - 1) continue;
            Cell next = c;
            next[a] += at ? 1 : -1;
            if (maps::in_range(next)) changes_.chunks.insert(maps::chunk_of(key_of(next)));
        }
    }
}

std::size_t VoxelEditor::select(std::span<const std::int64_t> given, Select how, bool review) {
    Keys keys = unique_of(given);
    std::erase_if(keys, [&](std::int64_t key) {
        return !voxels_.contains(key) || !visible(key) || (how != Select::Remove && !review && labeling && protect && labels_.get(key));
    });
    SelectionStep step{how, {}};
    if (how == Select::Replace) {
        step.keys = selected_.keys();
        if (step.keys.empty() && keys.empty()) return 0;
        touch(step.keys, false);
        selected_.clear(), selected_.add(keys);
    } else {
        std::erase_if(keys, [&](std::int64_t key) { return selected_.contains(key) == (how == Select::Add); });
        if (keys.empty()) return 0;
        how == Select::Add ? selected_.add(keys) : selected_.remove(keys);
        touch(keys, false);
        if (depth_ && how == Select::Add && std::exchange(stroke_selects_, true) && selection_steps_.back().how == Select::Add) {  // one stroke, one step
            auto& last = selection_steps_.back().keys;
            return last.insert(last.end(), keys.begin(), keys.end()), keys.size();
        }
        step.keys = keys;
    }
    touch(keys, false);
    selection_steps_.push_back(std::move(step));
    if (selection_steps_.size() > kSelectionSteps) selection_steps_.pop_front();
    return keys.size();
}

bool VoxelEditor::selection_back() {
    if (selection_steps_.empty()) return false;
    auto [how, keys] = std::move(selection_steps_.back());
    selection_steps_.pop_back();
    if (how == Select::Add) return selected_.remove(keys), touch(keys, false), true;
    if (how == Select::Replace) touch(selected_.keys(), false), selected_.clear();
    std::erase_if(keys, [&](std::int64_t key) { return !voxels_.contains(key) || !visible(key); });
    selected_.add(keys), touch(keys, false);
    return true;
}

std::size_t VoxelEditor::invert_selection() {
    Keys keys = visible_keys();
    std::erase_if(keys, [&](std::int64_t key) { return selected_.contains(key); });
    return select(keys, Select::Replace);
}

Keys VoxelEditor::with_class(std::uint16_t number) const {
    Keys keys = voxels_.keys();
    std::erase_if(keys, [&](std::int64_t key) { return labels_.get(key) != number; });
    return keys;
}

Keys VoxelEditor::mixed(double below) const { return labels_.mixed(voxels_.keys(), below); }

// ---- changes

void VoxelEditor::change(const Keys& add, const Keys& remove) {
    voxels_.remove(remove), voxels_.add(add);
    for (const auto& [keys, undone, done] : {std::tuple{&add, &removed_, &added_}, {&remove, &added_, &removed_}}) {
        Keys fresh;  // putting back what the last save had is no change
        for (const auto key : *keys)
            if (!undone->contains(key)) fresh.push_back(key);
        undone->remove(*keys), done->add(fresh);
    }
    selected_.remove(remove);
    touch(add, true), touch(remove, true);
}

VoxelEditor::Edited VoxelEditor::edit(std::span<const std::int64_t> wanted_add, std::span<const std::int64_t> wanted_remove) {
    Cells part{unique_of(wanted_add), unique_of(wanted_remove)};
    std::erase_if(part.added, [&](std::int64_t key) { return voxels_.contains(key); });
    std::erase_if(part.removed, [&](std::int64_t key) { return !voxels_.contains(key); });
    const Edited out{part.added.size(), part.removed.size()};
    if (!out.added && !out.removed) return out;
    const Step step(*this);
    change(part.added, part.removed);
    open_.bytes += 8 * (out.added + out.removed);
    if (auto* last = open_.parts.empty() ? nullptr : std::get_if<Cells>(&open_.parts.back()); last && !out.added && last->added.empty())
        last->removed.insert(last->removed.end(), part.removed.begin(), part.removed.end());  // a stroke that deletes
    else open_.parts.emplace_back(std::move(part));
    return out;
}

LabelEditor::Labeled VoxelEditor::label(std::span<const std::int64_t> given, std::uint16_t number) {
    Keys keys = unique_of(given);
    LabelEditor::Labeled out;
    std::erase_if(keys, [&](std::int64_t key) { return !voxels_.contains(key); });
    if (labeling && protect && number) out.kept = std::erase_if(keys, [&](std::int64_t key) { return labels_.get(key) != 0; });
    auto old = labels_.set(keys, number);
    out.changed = old.size();
    if (old.empty()) return out;
    const Step step(*this);
    Keys changed;
    for (const auto& entry : old) changed.push_back(entry.key);
    touch(changed, false);
    open_.bytes += old.size() * sizeof(old[0]);
    open_.parts.emplace_back(Labels{std::move(old), label_state_});
    label_state_ = ++states_;
    return out;
}

LabelEditor::Labeled VoxelEditor::label_selection(std::uint16_t number) {
    const Keys keys = selected_.keys();
    clear_selection();
    return label(keys, number);
}

labels::ClassList& VoxelEditor::edit_classes() {
    if (!depth_) throw std::logic_error("classes are changed inside an undo step");
    if (std::none_of(open_.parts.begin(), open_.parts.end(), [](const auto& part) { return std::holds_alternative<Classes>(part); })) {
        open_.parts.emplace_back(Classes{classes_, class_state_});
        open_.bytes += 4096;
        class_state_ = ++states_;
    }
    changes_.classes = true;
    return classes_;
}

void VoxelEditor::close_step() {
    if (--depth_ || open_.parts.empty()) return;
    for (const auto& record : redo_) undo_bytes_ -= record.bytes;
    redo_.clear();
    Record record = std::exchange(open_, {});
    record.booked = memory::Booking(memory::Category::Undo, record.bytes);
    undo_bytes_ += record.bytes;
    undo_.push_back(std::move(record));
    while (undo_bytes_ > undo_limit_ && undo_.size() > 1) undo_bytes_ -= undo_.front().bytes, undo_.pop_front();
}

bool VoxelEditor::swap_step(std::deque<Record>& from, std::deque<Record>& to, bool backwards) {
    if (depth_ || from.empty()) return false;
    Record record = std::move(from.back());
    from.pop_back();
    const auto trade = [&](auto& part) {
        using Part = std::decay_t<decltype(part)>;
        if constexpr (std::is_same_v<Part, Cells>) {
            backwards ? change(part.removed, part.added) : change(part.added, part.removed);
        } else if constexpr (std::is_same_v<Part, Labels>) {
            labels_.put_back(part.old);
            Keys keys;
            for (const auto& entry : part.old) keys.push_back(entry.key);
            touch(keys, false), std::swap(part.state, label_state_);
        } else {
            std::swap(part.list, classes_), std::swap(part.state, class_state_);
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

std::vector<std::string> VoxelEditor::losses(const fs::path& path) const {
    const auto format = io::format_of_extension(path);
    if (!leaves_.size() || format == io::Format::Ot) return {};
    std::vector<std::string> out;
    if (format != io::Format::Bt && leaves_.has_free()) out.emplace_back("free_space");
    if (leaves_.graded()) out.emplace_back("values");
    if (!leaves_.colours.empty()) out.emplace_back("colours");
    return out;
}

void VoxelEditor::write(const fs::path& path) const {
    if (voxels_.empty()) throw std::runtime_error("the map is empty: there is nothing to save");
    const auto format = io::format_of_extension(path);
    const Keys keys = voxels_.keys();
    const bool tree = format == io::Format::Bt || format == io::Format::Ot;
    if (tree) {
        (format == io::Format::Bt ? maps::write_bt : maps::write_ot)(path, keys, resolution_, leaves_.size() ? &leaves_ : nullptr);
    } else if (format == io::Format::Npz) {
        std::vector<double> centres;
        centres.reserve(3 * keys.size());
        for (const auto key : keys)
            for (const double v : centre(key)) centres.push_back(v);
        io::write_npz_compressed(path, {{"centers", {keys.size(), 3}, io::Scalar::F8, centres.data()}, {"resolution", {}, io::Scalar::F8, &resolution_}});
    } else {
        std::vector<io::Field> fields = {{"x", io::Scalar::F4}, {"y", io::Scalar::F4}, {"z", io::Scalar::F4}};
        if (labels_.any()) fields.push_back({"label", io::Scalar::U2});
        io::RecordTable table(std::move(fields), keys.size());
        for (std::size_t row = 0; row < keys.size(); ++row) {
            const Eigen::Vector3d at = centre(keys[row]);
            for (std::size_t a = 0; a < 3; ++a) table.set(row, table.fields()[a], at[static_cast<int>(a)]);
            if (labels_.any()) table.set(row, table.fields()[3], labels_.get(keys[row]));
        }
        io::save_cloud(path, table, format);
    }
    std::error_code ec;
    if (!labels_.any()) {  // nothing is labeled: voxel labels of the map that was replaced must not turn up on this one
        const fs::path old = beside(path, ".labels.npz");
        if ((!tree && format != io::Format::Npz) || !fs::is_regular_file(old, ec)) return;
        const auto names = io::zip_names(old);
        if (std::find(names.begin(), names.end(), "keys.npy") != names.end()) fs::remove(old, ec);
        return;
    }
    classes_.save(beside(path, ".labels.yaml"));
    if (!tree && format != io::Format::Npz) return;
    Keys labeled;
    std::vector<std::uint16_t> cls;
    for (const auto key : keys)
        if (const auto number = labels_.get(key)) labeled.push_back(key), cls.push_back(number);
    io::write_npz_compressed(beside(path, ".labels.npz"), {{"keys", {labeled.size()}, io::Scalar::I8, labeled.data()}, {"cls", {cls.size()}, io::Scalar::U2, cls.data()}});
}

void VoxelEditor::save(const fs::path& path) {
    write(path);
    path_ = path;
    touch(added_.keys(), false);  // no longer drawn as added
    added_.clear(), removed_.clear();
    saved_labels_ = label_state_, saved_classes_ = class_state_;
}

algo::GridCells VoxelEditor::plan(double low, double high, std::uint8_t empty) const {
    Keys obstacles, surface;
    for (const auto key : voxels_.keys()) {
        const auto* info = classes_.find(labels_.get(key));
        const auto role = info ? info->role : labels::Role::Obstacle;
        if (role == labels::Role::Obstacle) obstacles.push_back(key);
        else if (role == labels::Role::Free) surface.push_back(key);
    }
    return algo::voxels_to_grid(obstacles, resolution_, std::min(low, high), std::max(low, high), empty, surface);
}

// ---- for drawing

std::vector<VoxelFace> VoxelEditor::faces(ChunkId id) const {
    std::vector<VoxelFace> out;
    const auto* chunk = voxels_.chunk(id);
    if (!chunk) return out;
    const bool all = clip_.everything();
    const bool any_selected = selected_.chunk(id), any_added = added_.chunk(id) && !labeling;
    maps::KeySet::each(id, *chunk, [&](std::int64_t key) {
        if (!all && !clip_.keeps(centre(key))) return;
        const Cell c = cell_of(key);
        std::uint32_t place = 0, word = 0;
        bool known = false;
        for (std::uint32_t side = 0; side < 6; ++side) {
            const std::size_t a = side / 2;
            const int at = c[a] & (maps::kChunk - 1), by = side % 2 ? 1 : -1;
            Cell next = c;
            next[a] += by;
            const bool inside = at + by >= 0 && at + by < maps::kChunk;
            if (maps::in_range(next)) {
                const std::int64_t other = key_of(next);
                if ((inside ? maps::KeySet::has(*chunk, other) : voxels_.contains(other)) && (all || clip_.keeps(centre(other)))) continue;
            }
            if (!known) {
                known = true;
                place = static_cast<std::uint32_t>((c[0] & 63) | (c[1] & 63) << 6 | (c[2] & 63) << 12);
                word = labels_.any() ? labels_.get(key) : 0u;
                if (any_selected && selected_.contains(key)) word |= kSelectedFace;
                else if (any_added && added_.contains(key)) word |= kAddedFace;
            }
            out.push_back({place | side << 18, word});
        }
    });
    return out;
}

// ---- points and voxels

VoxelBuilder::VoxelBuilder(double size, labels::ClassList classes, std::set<std::uint16_t> left_out) : size_(size), classes_(std::move(classes)), left_out_(std::move(left_out)) {
    if (!(size > 0)) throw std::runtime_error("the voxel size must be greater than zero");
}

void VoxelBuilder::settle() {
    std::sort(votes_.begin(), votes_.end(), [](const Votes& a, const Votes& b) { return a.voxel_class < b.voxel_class; });
    std::size_t kept = 0;
    for (std::size_t k = 0; k < votes_.size(); ++k) {
        if (kept && votes_[kept - 1].voxel_class == votes_[k].voxel_class) votes_[kept - 1].points += votes_[k].points;
        else votes_[kept++] = votes_[k];
    }
    votes_.resize(kept), settled_ = kept;
}

void VoxelBuilder::add(algo::Xyz xyz, std::span<const std::uint16_t> cls) {
    for (std::size_t p = 0; p < algo::count(xyz); ++p) {
        const std::uint16_t number = cls.empty() ? std::uint16_t{0} : cls[p];
        if (left_out_.count(number)) continue;
        double at[3];
        bool good = true;
        for (std::size_t a = 0; a < 3; ++a) at[a] = std::floor(xyz[3 * p + a] / size_ + 1e-9), good = good && at[a] >= -32768 && at[a] < 32768;  // false for NaN
        if (good) votes_.push_back({static_cast<std::uint64_t>(key_of({static_cast<std::int32_t>(at[0]), static_cast<std::int32_t>(at[1]), static_cast<std::int32_t>(at[2])})) << 16 | number, 1});
    }
    if (votes_.size() > 2 * settled_ + 1'000'000) settle();
}

std::unique_ptr<VoxelEditor> VoxelBuilder::finish() {
    settle();
    std::unordered_map<std::uint16_t, std::size_t> rank;  // who wins when votes are equal
    const auto dominant = classes_.dominant(), priority = classes_.priority();
    for (const auto* list : {&dominant, &priority})
        for (const auto number : *list) rank.try_emplace(number, rank.size());
    const std::set<std::uint16_t> wins(dominant.begin(), dominant.end());
    const auto rank_of = [&](std::uint16_t number) { const auto found = rank.find(number); return found == rank.end() ? rank.size() : found->second; };
    Keys keys;
    std::vector<std::uint16_t> cls;
    std::vector<float> purity;
    bool any = false;
    for (std::size_t k = 0; k < votes_.size();) {
        const std::uint64_t voxel = votes_[k].voxel_class >> 16;
        std::uint16_t best = 0;
        double best_weight = -1, best_votes = 0, total = 0;
        for (; k < votes_.size() && votes_[k].voxel_class >> 16 == voxel; ++k) {
            const auto number = static_cast<std::uint16_t>(votes_[k].voxel_class & 0xFFFF);
            if (!number) continue;  // unlabeled points do not vote
            const double votes = votes_[k].points, weight = wins.count(number) ? 1e18 : votes;
            total += votes;
            if (weight > best_weight || (weight == best_weight && rank_of(number) < rank_of(best))) best = number, best_weight = weight, best_votes = votes;
        }
        keys.push_back(static_cast<std::int64_t>(voxel)), cls.push_back(best), purity.push_back(total > 0 ? static_cast<float>(best_votes / total) : 1.0f);
        any = any || best;
    }
    votes_ = {}, settled_ = 0;
    maps::VoxelLabels labels;
    if (any) labels = maps::VoxelLabels(keys, std::move(cls), std::move(purity));
    return std::make_unique<VoxelEditor>(keys, size_, std::move(labels), classes_);
}

Restored restore_points(algo::Xyz xyz, std::span<const std::uint16_t> cls, std::span<const std::uint32_t> object, const VoxelEditor& map, const std::set<std::uint16_t>& left_out) {
    Restored out;
    const std::size_t n = algo::count(xyz);
    const auto keys = algo::point_keys(xyz, map.resolution());
    out.kept = memory::BitSet(n, memory::Category::Scratch);
    maps::KeySet covered(memory::Category::Scratch), touched(memory::Category::Scratch);
    std::unordered_map<std::int64_t, std::uint16_t> edited;
    for (const auto& [key, number] : map.labels().edited()) edited.emplace(key, number);
    for (std::size_t p = 0; p < n; ++p) {
        const auto number = cls.empty() ? std::uint16_t{0} : cls[p];
        const bool outside = left_out.count(number) > 0, present = map.voxels().contains(keys[p]);
        if (!outside && !present) { ++out.dropped; continue; }
        out.kept.set(p);
        out.cls.push_back(number), out.object.push_back(object.empty() ? 0u : object[p]);
        if (outside) continue;  // never was in the map: back as it was
        const std::int64_t one[1] = {keys[p]};
        covered.add(one);
        if (const auto found = edited.find(keys[p]); found != edited.end()) {
            out.cls.back() = found->second, out.object.back() = 0, ++out.relabeled;
            out.relabeled_voxels += touched.add(one);
        }
    }
    for (const auto key : map.voxels().keys()) {
        if (covered.contains(key)) continue;
        for (const double v : map.centre(key)) out.fresh.push_back(v);
        out.cls.push_back(map.labels().get(key)), out.object.push_back(0);
    }
    return out;
}

Applied apply_map(LabelEditor& points, const VoxelEditor& map, const std::vector<std::size_t>& frames, const std::set<std::uint16_t>& left_out, const LabelEditor::Progress& progress) {
    Applied out;
    std::unordered_map<std::int64_t, std::uint16_t> edited;
    for (const auto& [key, number] : map.labels().edited()) edited.emplace(key, number);
    maps::KeySet covered(memory::Category::Scratch);
    Document& document = points.document();
    std::map<std::uint16_t, Points> relabeled;
    Points gone;
    for (std::size_t done = 0; done < frames.size(); ++done) {
        if (progress) progress(done, frames.size());
        const Frame& frame = document.frame(frames[done]);
        std::map<std::uint16_t, std::vector<std::uint32_t>> classes;
        std::vector<std::uint32_t> deleted;
        Keys seen;
        for (std::size_t p = 0; p < frame.size(); ++p) {
            if (frame.gone(p) || left_out.count(frame.suggested(p) ? std::uint16_t{0} : frame.cls(p))) continue;
            const Eigen::Vector3d at = frame.world(p);
            Cell cell{};
            bool good = at.allFinite();
            for (int a = 0; a < 3 && good; ++a) {
                const double c = std::floor(at[a] / map.resolution() + 1e-9);
                good = c >= -32768 && c < 32768, cell[static_cast<std::size_t>(a)] = good ? static_cast<std::int32_t>(c) : 0;
            }
            if (!good) continue;
            const std::int64_t key = key_of(cell);
            if (!map.voxels().contains(key)) {
                if (!document.sequence()) deleted.push_back(static_cast<std::uint32_t>(p));
                continue;
            }
            if (seen.empty() || seen.back() != key) seen.push_back(key);
            if (const auto found = edited.find(key); found != edited.end() && (frame.cls(p) != found->second || frame.suggested(p))) classes[found->second].push_back(static_cast<std::uint32_t>(p));
        }
        covered.add(seen);
        for (auto& [number, ids] : classes) relabeled[number].push_back({frames[done], std::move(ids)});
        if (!deleted.empty()) gone.push_back({frames[done], std::move(deleted)});
    }
    for (const auto id : map.voxels().chunks()) maps::KeySet::each(id, *map.voxels().chunk(id), [&](std::int64_t key) { out.without_points += !covered.contains(key); });
    const LabelEditor::Step step(points);
    for (const auto& [number, some] : relabeled) {
        if (number && !document.classes().contains(number)) {
            const auto* info = map.classes().find(number);
            points.edit_classes().set(number, map.classes().name(number), info ? std::optional(info->rgb) : std::nullopt, info ? info->role : labels::Role::Obstacle);
        }
        out.relabeled += points.assign(some, number, 0u);
    }
    if (!gone.empty()) out.removed = points.remove(gone);
    return out;
}

}  // namespace mapbarber::session
