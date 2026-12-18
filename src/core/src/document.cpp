// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/session/document.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/export/standard.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"

namespace mapbarber::session {

namespace fs = std::filesystem;

namespace {
constexpr double kFar = 4096.0;  // beyond this, float32 is coarser than about 0.25 mm: use an origin of its own
constexpr std::size_t kSample = 200'000;

memory::Buffer<std::uint32_t> words(const io::Labels& labels) {  // SemanticKITTI .label words
    if (labels.cls.empty() && labels.inst.empty()) return {};
    const std::size_t n = std::max(labels.cls.size(), labels.inst.size());
    auto out = memory::Buffer<std::uint32_t>::uninitialized(n, memory::Category::Labels);
    std::uint32_t any = 0;
    for (std::size_t p = 0; p < n; ++p) {
        out[p] = (labels.cls.empty() ? 0u : labels.cls[p]) | ((labels.inst.empty() ? 0u : labels.inst[p] & 0xFFFFu) << 16);
        any |= out[p];
    }
    return any ? std::move(out) : memory::Buffer<std::uint32_t>{};
}

bool wide(const io::Labels& labels) {
    return std::any_of(labels.inst.begin(), labels.inst.end(), [](std::uint32_t v) { return v > 0xFFFFu; });
}

// Colours stored in the file (cloud_editor.point_colours): packed rgb / rgba, or three channels (0..1 or 0..255).
memory::Buffer<std::uint32_t> colours(const io::RecordTable& table) {
    for (const char* packed : {"rgb", "rgba"}) {
        const io::Field* field = table.find(packed);
        if (!field || field->bytes() != 4) continue;
        auto out = memory::Buffer<std::uint32_t>::uninitialized(table.size(), memory::Category::Points);
        for (std::size_t p = 0; p < table.size(); ++p) {
            std::uint32_t value;
            std::memcpy(&value, table.record(p) + field->offset, 4);
            out[p] = value & 0xFFFFFFu;
        }
        return out;
    }
    for (const auto& names : {std::array{"red", "green", "blue"}, std::array{"r", "g", "b"}}) {
        const io::Field* fields[3] = {table.find(names[0]), table.find(names[1]), table.find(names[2])};
        if (!fields[0] || !fields[1] || !fields[2]) continue;
        double top = 0;
        for (std::size_t p = 0; p < table.size(); ++p)
            for (const auto* field : fields) top = std::max(top, table.get(p, *field));
        auto out = memory::Buffer<std::uint32_t>::uninitialized(table.size(), memory::Category::Points);
        for (std::size_t p = 0; p < table.size(); ++p) {
            std::uint32_t value = 0;
            for (const auto* field : fields)
                value = (value << 8) | static_cast<std::uint32_t>(std::clamp(table.get(p, *field) * (top <= 1.0 ? 255.0 : 1.0), 0.0, 255.0));
            out[p] = value;
        }
        return out;
    }
    return {};
}

// What may colour points besides height, colours and labels: numeric fields of one value a point (cloud_editor).
std::vector<std::string> fields_of(const io::RecordTable& table) {
    static const std::set<std::string> skipped = {"x", "y", "z", "rgb", "rgba", "red", "green", "blue", "alpha", "r", "g", "b", "a", "label", "instance"};
    std::vector<std::string> out;
    if (table.synthetic) return out;
    for (const auto& field : table.fields()) {
        std::string lowered = field.name;
        std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (field.count == 1 && !skipped.count(lowered)) out.push_back(field.name);
    }
    return out;
}

// The field that colours the points, else intensity, else nothing.
const io::Field* colouring(const io::RecordTable& table, const std::string& field) {
    if (table.synthetic) return nullptr;
    if (const auto* chosen = table.find(field)) return chosen;
    return table.find("intensity");
}

void fill(Frame& frame, const io::RecordTable& table, const std::string& field) {
    const io::Field* intensity = colouring(table, field);
    const std::size_t n = table.size();
    for (std::size_t p = 0; p < n; ++p) {
        const Eigen::Vector3d first(table.coordinate(p, 0), table.coordinate(p, 1), table.coordinate(p, 2));
        if (!first.allFinite()) continue;
        if (first.cwiseAbs().maxCoeff() > kFar) frame.origin = first.array().round();
        break;
    }
    frame.own = memory::Buffer<io::KittiPoint>::uninitialized(n, memory::Category::Points);
    const auto all = static_cast<std::ptrdiff_t>(n);
#pragma omp parallel for schedule(static)
    for (std::ptrdiff_t k = 0; k < all; ++k) {
        const auto p = static_cast<std::size_t>(k);
        frame.own[p] = {static_cast<float>(table.coordinate(p, 0) - frame.origin[0]), static_cast<float>(table.coordinate(p, 1) - frame.origin[1]),
                        static_cast<float>(table.coordinate(p, 2) - frame.origin[2]), intensity ? static_cast<float>(table.get(p, *intensity)) : 0.0f};
    }
    frame.rgb = colours(table);
}

void measure(Frame& frame) {
    float low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (const auto& p : frame.points()) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
        low[0] = std::min(low[0], p.x), low[1] = std::min(low[1], p.y), low[2] = std::min(low[2], p.z);
        high[0] = std::max(high[0], p.x), high[1] = std::max(high[1], p.y), high[2] = std::max(high[2], p.z);
    }
    if (low[0] > high[0]) return;
    frame.bounds.low = Eigen::Vector3d(low[0], low[1], low[2]) + frame.origin;
    frame.bounds.high = Eigen::Vector3d(high[0], high[1], high[2]) + frame.origin;
}
}  // namespace

std::unique_ptr<Document> Document::open(const std::string& path) {
    std::unique_ptr<Document> out(new Document());  // the constructor is private
    out->path_ = path, out->source_ = path;
    const auto format = io::detect(path);
    if (format == io::Format::Frames) return open(path, datasets::open_sequence(path));
    if (format == io::Format::Bt || format == io::Format::Ot || format == io::Format::Yaml || format == io::Format::Pgm ||
        format == io::Format::Png || format == io::Format::Bmp)
        throw std::runtime_error(fs::path(path).filename().string() + ": a map, not a point cloud");
    const auto table = io::read_cloud(path);
    auto frame = std::make_unique<Frame>();
    fill(*frame, table, out->coloured_);
    out->fields_ = fields_of(table);
    // Labels and boxes kept beside the file come first (cloud_editor: _initial_labels), then its own fields.
    const auto beside = [&](const char* suffix) { return fs::path(path + suffix); };
    std::error_code ec;
    io::Labels own;
    if (fs::is_regular_file(beside(".labels.npz"), ec)) {
        try {
            own = io::read_label_file(beside(".labels.npz"), table.size());
        } catch (const std::runtime_error&) {  // of another version of the cloud
        }
    }
    if (own.cls.empty()) own = io::table_labels(table);
    out->wide_objects_ = wide(own);
    frame->labels = words(own);
    if (fs::is_regular_file(beside(".boxes.json"), ec)) frame->boxes = labels::load_boxes(beside(".boxes.json"));
    measure(*frame);
    out->intensity_ = !table.synthetic && table.has("intensity"), out->rgb_ = !frame->rgb.empty();
    out->classes_ = labels::ClassList("indoor");
    for (const fs::path& list : {beside(".labels.yaml"), fs::absolute(path).parent_path() / "labels.yaml"})
        if (fs::is_regular_file(list, ec)) { out->classes_ = labels::ClassList::load(list); break; }
    out->names_ = {fs::path(path).filename().string()};
    out->frames_.push_back(std::move(frame));
    return out;
}

io::RecordTable Document::records() const {
    if (sequence_) throw std::logic_error("the points of frames are not edited");
    if (source_.empty()) return kept_.clone();
    auto file = io::read_cloud(source_);
    if (!lost_.size()) {
        if (file.size() != frames_[0]->size()) throw std::runtime_error(source_.string() + " has changed on disk; save under another name");
        return file;
    }
    auto here = memory::BitSet(lost_.size(), memory::Category::Scratch, true);
    lost_.for_each([&](std::size_t p) { here.reset(p); });
    try {
        return io::RecordTable::woven(here, file, kept_);
    } catch (const std::runtime_error&) {
        throw std::runtime_error(source_.string() + " has changed on disk");
    }
}

void Document::moved(const fs::path& path, const io::RecordTable& whole, const memory::BitSet& left) {
    const auto format = io::format_of_extension(path);
    const bool same_file = fs::weakly_canonical(path) == fs::weakly_canonical(source_.empty() ? fs::path(path_) : source_);
    // These two hold every field exactly, so the new file can stand in for the old one; anything else cannot.
    const bool exact = (format == io::Format::Pcd || format == io::Format::Ply) && io::cloud_fields(whole, format).second.empty() && !whole.has_precise_coordinates();
    std::vector<std::uint32_t> lost;
    absent_ = memory::BitSet(left.size(), memory::Category::Labels);
    for (std::size_t p = 0; p < left.size(); ++p)
        if (!left.test(p)) lost.push_back(static_cast<std::uint32_t>(p)), absent_.set(p);
    if (exact) kept_ = whole.take(lost), lost_ = absent_.clone(), source_ = path;
    else if (same_file) kept_ = whole.clone(), source_.clear(), lost_ = {};  // the old file is gone: all its records stay here
    path_ = path.string(), names_ = {path.filename().string()};
}

std::string Document::title() const {
    return sequence_ ? sequence_->title() : fs::path(path_).filename().string();
}

Eigen::Matrix4d Document::pose(std::size_t index) const {
    return sequence_ && sequence_->poses() ? (*sequence_->poses())[index] : Eigen::Matrix4d(Eigen::Matrix4d::Identity());
}

bool Document::labeled(std::size_t index) const {
    if (frames_[index]) return !frames_[index]->labels.empty();
    std::error_code ec;
    return sequence_ && (sequence_->is_raw_scan(index) ? sequence_->has_labels(index) : fs::is_regular_file(sequence_->label_path(index), ec));
}

bool Document::boxed(std::size_t index) const {
    if (frames_[index]) return !frames_[index]->boxes.empty();
    std::error_code ec;
    return sequence_ && (fs::is_regular_file(sequence_->box_path(index), ec) || sequence_->has_ground_truth(index));
}

Frame& Document::frame(std::size_t index) {
    auto& slot = frames_.at(index);
    if (slot) return *slot;
    auto frame = std::make_unique<Frame>();
    frame->pose = pose(index);
    const std::string file = sequence_->paths()[index].filename().string();
    if (sequence_->is_raw_scan(index) && !file.ends_with(".pcd.bin") && fs::file_size(sequence_->paths()[index]) % sizeof(io::KittiPoint) == 0)
        frame->scan = sequence_->scan(index);
    else
        fill(*frame, sequence_->load(index), coloured_);
    if (sequence_->has_labels(index)) {
        const auto read = sequence_->labels(index);
        wide_objects_ = wide_objects_ || wide(read);
        frame->labels = words(read);
        if (!frame->labels.empty() && frame->labels.size() != frame->points().size())
            throw std::runtime_error(names_[index] + ": " + std::to_string(frame->labels.size()) + " labels for " + std::to_string(frame->points().size()) + " points");
    }
    frame->boxes = exporting::boxes_of(*sequence_, index, classes_);
    measure(*frame);
    slot = std::move(frame);
    return *slot;
}

template <typename Value>
std::pair<double, double> Document::range_of(const std::vector<std::size_t>& shown, Value value) {
    std::size_t total = 0;
    for (const auto index : shown) total += frame(index).points().size();
    const std::size_t step = std::max<std::size_t>(1, total / kSample);
    std::vector<double> sample;
    sample.reserve(total / step + shown.size());
    for (const auto index : shown) {
        const Frame& f = frame(index);
        const Eigen::Matrix4d pose = f.points_pose();
        const auto points = f.points();
        for (std::size_t p = 0; p < points.size(); p += step)
            if (const double v = value(points[p], pose); std::isfinite(v)) sample.push_back(v);
    }
    if (sample.empty()) return {0.0, 1.0};
    const auto low = sample.begin() + static_cast<std::ptrdiff_t>(sample.size() / 100);
    const auto high = sample.begin() + static_cast<std::ptrdiff_t>((sample.size() - 1) - sample.size() / 100);
    std::nth_element(sample.begin(), low, sample.end());
    const double least = *low;
    std::nth_element(sample.begin(), high, sample.end());
    return {least, std::max(*high, least + 1e-6)};
}

std::pair<double, double> Document::height_range(const std::vector<std::size_t>& shown) {
    return range_of(shown, [](const io::KittiPoint& p, const Eigen::Matrix4d& pose) { return pose(2, 0) * p.x + pose(2, 1) * p.y + pose(2, 2) * p.z + pose(2, 3); });
}

std::unique_ptr<Document> Document::open(const std::string& path, std::unique_ptr<frames::Sequence> sequence) {
    std::unique_ptr<Document> out(new Document());  // the constructor is private
    out->path_ = path, out->source_ = path;
    out->sequence_ = std::move(sequence);
    out->classes_ = exporting::classes_of(*out->sequence_);
    out->names_ = out->sequence_->names();
    out->frames_.resize(out->names_.size());
    const Frame& first = out->frame(0);
    out->intensity_ = first.scan.has_value();
    if (first.scan) out->fields_ = {"intensity"};
    if (!first.scan) {
        const auto table = out->sequence_->load(0);
        out->intensity_ = !table.synthetic && table.has("intensity");
        out->fields_ = fields_of(table);
    }
    out->rgb_ = !first.rgb.empty();
    return out;
}

void Document::use_poses(const std::filesystem::path& path) {
    if (!sequence_) throw std::logic_error("a single cloud has no frame poses");
    sequence_->use_poses(path);
    for (std::size_t index = 0; index < frames_.size(); ++index)
        if (frames_[index]) frames_[index]->pose = pose(index);
}

void Document::drop_poses() {
    if (!sequence_) return;
    sequence_->drop_poses();
    for (auto& frame : frames_)
        if (frame) frame->pose = Eigen::Matrix4d::Identity();
}

std::size_t Document::estimate(std::size_t index) {
    if (frames_.at(index)) return frames_[index]->size();
    const fs::path& path = sequence_->paths()[index];
    std::error_code ec;
    if (sequence_->is_raw_scan(index)) {
        const auto bytes = fs::file_size(path, ec);
        if (!ec) return static_cast<std::size_t>(bytes) / (path.string().ends_with(".pcd.bin") ? 20 : 16);
    }
    return frame(index).size();
}

void Document::colour_by(const std::string& field) {
    if (field == coloured_) return;
    coloured_ = field;
    for (std::size_t index = 0; index < frames_.size(); ++index) {
        Frame* frame = frames_[index].get();
        if (!frame || frame->scan) continue;  // a mapped scan has nothing but intensity
        const io::RecordTable table = sequence_ ? sequence_->load(index) : records();
        if (table.size() != frame->own.size()) throw std::runtime_error(names_[index] + " has changed on disk");
        const io::Field* chosen = colouring(table, field);
        const auto all = static_cast<std::ptrdiff_t>(table.size());
#pragma omp parallel for schedule(static)
        for (std::ptrdiff_t k = 0; k < all; ++k) {
            const auto p = static_cast<std::size_t>(k);
            frame->own[p].intensity = chosen ? static_cast<float>(table.get(p, *chosen)) : 0.0f;
        }
    }
}

std::pair<double, double> Document::intensity_range(const std::vector<std::size_t>& shown) {
    return range_of(shown, [](const io::KittiPoint& p, const Eigen::Matrix4d&) { return static_cast<double>(p.intensity); });
}

}  // namespace mapbarber::session
