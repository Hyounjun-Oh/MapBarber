// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/datasets/argoverse.hpp"

#include <Eigen/LU>
#include <algorithm>
#include <cstdlib>
#include <numeric>
#include <stdexcept>

#include "mapbarber/labels/boxes.hpp"
#include "mapbarber/labels/concepts.hpp"

namespace mapbarber::datasets::argoverse {

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;

const std::vector<std::string>& categories() {
    static const std::vector<std::string> all = {
        "ANIMAL", "ARTICULATED_BUS", "BICYCLE", "BICYCLIST", "BOLLARD", "BOX_TRUCK", "BUS", "CONSTRUCTION_BARREL",
        "CONSTRUCTION_CONE", "DOG", "LARGE_VEHICLE", "MESSAGE_BOARD_TRAILER", "MOBILE_PEDESTRIAN_CROSSING_SIGN",
        "MOTORCYCLE", "MOTORCYCLIST", "OFFICIAL_SIGNALER", "PEDESTRIAN", "RAILED_VEHICLE", "REGULAR_VEHICLE",
        "SCHOOL_BUS", "SIGN", "STOP_SIGN", "STROLLER", "TRAFFIC_LIGHT_TRAILER", "TRUCK", "TRUCK_CAB",
        "VEHICULAR_TRAILER", "WHEELCHAIR", "WHEELED_DEVICE", "WHEELED_RIDER"};
    return all;
}

labels::ClassList class_list() {
    labels::ClassList classes("blank");
    for (std::size_t i = 0; i < categories().size(); ++i) classes.set(static_cast<long>(i + 1), categories()[i]);
    return classes;
}

namespace {

bool is_log(const fs::path& folder) {
    std::error_code ec;
    return fs::is_directory(folder / "sensors" / "lidar", ec) && fs::is_regular_file(folder / "city_SE3_egovehicle.feather", ec);
}

// The timestamp a sweep file is named after, or nullopt for other names.
std::optional<std::int64_t> stamp_of(const std::string& name) {
    if (!name.ends_with(".feather")) return std::nullopt;
    const std::string digits = name.substr(0, name.size() - 8);
    if (digits.empty() || digits.size() > 18 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    return std::strtoll(digits.c_str(), nullptr, 10);
}

}  // namespace

std::optional<Found> find(const fs::path& folder) {
    if (is_log(folder)) return Found{folder.parent_path(), {folder.filename().string()}, folder.filename().string()};
    std::error_code ec;
    std::vector<std::string> logs;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (is_log(entry.path())) logs.push_back(entry.path().filename().string());
    if (logs.empty()) return std::nullopt;
    std::sort(logs.begin(), logs.end());
    return Found{folder, logs, std::nullopt};
}

std::unique_ptr<frames::Sequence> load(const fs::path& root, const std::string& part) {
    return std::make_unique<ArgoverseSequence>(root / part);
}

ArgoverseSequence::ArgoverseSequence(const fs::path& folder) {
    folder_ = folder, scan_folder_ = folder / "sensors" / "lidar";
    std::vector<std::pair<std::int64_t, std::string>> sweeps;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(scan_folder_, ec)) {
        const std::string name = entry.path().filename().string();
        if (!name.ends_with(".feather")) continue;
        const auto stamp = stamp_of(name);
        if (!stamp) throw std::runtime_error("an Argoverse 2 sweep is not named after its timestamp: " + name);
        sweeps.emplace_back(*stamp, name);
    }
    if (sweeps.empty()) throw std::runtime_error("the log holds no LiDAR sweeps");
    std::sort(sweeps.begin(), sweeps.end());
    for (const auto& [stamp, name] : sweeps) {
        paths_.push_back(scan_folder_ / name);
        names_.push_back(name.substr(0, name.size() - 8));
    }
    layout_ = frames::Layout::Argoverse2, dataset_ = "Argoverse 2";
    title_ = "Argoverse 2 " + folder.filename().string().substr(0, 8);
    work_folder_ = folder / "mapbarber";

    // The ego pose nearest in time to each sweep.
    const auto poses = io::read_feather(folder / "city_SE3_egovehicle.feather");
    const auto& stamps = poses.at("timestamp_ns");
    if (poses.rows == 0) throw std::runtime_error("city_SE3_egovehicle.feather holds no poses");
    const auto value = [&](const char* name, std::size_t row) { return poses.at(name).number(row); };
    for (const auto& [stamp, name] : sweeps) {
        std::size_t row = 0;
        std::int64_t best = 0;
        for (std::size_t r = 0; r < poses.rows; ++r) {  // the first of equally near ones, as numpy.argmin
            const std::int64_t at = stamps.kind == io::FeatherColumn::Kind::Integer ? stamps.integers[r] : static_cast<std::int64_t>(stamps.number(r));
            const std::int64_t gap = at > stamp ? at - stamp : stamp - at;
            if (r == 0 || gap < best) row = r, best = gap;
        }
        const Eigen::Matrix3d turn = labels::quaternion_matrix(value("qw", row), value("qx", row), value("qy", row), value("qz", row));
        globals_.push_back(labels::rigid(turn, Eigen::Vector3d(value("tx_m", row), value("ty_m", row), value("tz_m", row))));
    }
    frames::Poses relative;
    const Eigen::Matrix4d back = globals_[0].inverse();
    for (const auto& g : globals_) relative.push_back(back * g);
    poses_ = std::move(relative), pose_source_ = "city_SE3_egovehicle";

    if (fs::is_regular_file(folder / "annotations.feather", ec)) {
        annotations_ = io::read_feather(folder / "annotations.feather");
        const auto& times = annotations_->at("timestamp_ns");
        const auto& tracks = annotations_->at("track_uuid");
        std::vector<std::size_t> order(annotations_->rows);
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return times.integers.at(a) < times.integers.at(b); });
        for (const auto row : order) numbers_.emplace(tracks.texts.at(row), static_cast<std::uint32_t>(numbers_.size() + 1));
    }
}

io::RecordTable ArgoverseSequence::load(std::size_t index) const {
    const auto columns = io::read_feather(paths_.at(index));
    io::RecordTable table({{"x", io::Scalar::F4}, {"y", io::Scalar::F4}, {"z", io::Scalar::F4}, {"intensity", io::Scalar::F4}, {"laser_number", io::Scalar::F4}},
                          columns.rows, memory::Category::Points);
    for (const char* name : {"x", "y", "z", "intensity", "laser_number"}) {
        const auto* column = columns.find(name);
        if (!column) {
            if (name[1] == '\0') throw std::runtime_error(paths_[index].string() + " has no " + name + " column");
            continue;  // stays 0, as in Python
        }
        const auto& field = *table.find(name);
        for (std::size_t r = 0; r < columns.rows; ++r) table.set(r, field, static_cast<float>(column->number(r)));
    }
    return table;
}

std::vector<labels::Box> ArgoverseSequence::ground_truth(std::size_t index, labels::Resolver& resolve) const {
    std::vector<labels::Box> out;
    if (!annotations_) return out;
    const auto& a = *annotations_;
    const std::int64_t stamp = std::strtoll(names_.at(index).c_str(), nullptr, 10);
    const auto& times = a.at("timestamp_ns");
    const auto number = [&](const char* name, std::size_t row) { return a.at(name).number(row); };
    for (std::size_t row = 0; row < a.rows; ++row) {
        if (times.integers.at(row) != stamp) continue;
        const Eigen::Matrix3d turn = labels::quaternion_matrix(number("qw", row), number("qx", row), number("qy", row), number("qz", row));
        const std::string track = a.at("track_uuid").texts.at(row);
        labels::Box box;
        box.cls = resolve(a.at("category").texts.at(row));
        box.instance = numbers_.at(track);
        box.center = {number("tx_m", row), number("ty_m", row), number("tz_m", row)};
        box.size = {number("length_m", row), number("width_m", row), number("height_m", row)};
        box.yaw = labels::upright(turn);
        json fields = json::object();
        fields["track_uuid"] = track;
        fields["num_interior_pts"] = static_cast<std::int64_t>(number("num_interior_pts", row));
        out.push_back(labels::boxed(box, "argoverse2", std::move(fields), box.cls));
    }
    return out;
}

fs::path ArgoverseSequence::label_path(std::size_t index) const { return work_folder_ / "labels" / (names_.at(index) + ".label"); }

bool ArgoverseSequence::has_labels(std::size_t index) const {
    std::error_code ec;
    return fs::is_regular_file(label_path(index), ec);
}

}  // namespace mapbarber::datasets::argoverse
