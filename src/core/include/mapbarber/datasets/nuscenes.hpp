// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// nuScenes and datasets in its schema (nuscenes.py of the Python version): the LIDAR_TOP keyframes of one scene, its
// boxes, lidarseg and panoptic labels; and a writer of the same schema.
//
// Read: `dataroot/<version>/*.json` tables, `samples/LIDAR_TOP/*.pcd.bin`, boxes in the global frame, lidarseg
// (uint8 category index per point) and panoptic (.npz, uint16 index * 1000 + instance). Only the records of the open
// scene are kept: the large tables (sample_data, ego_pose, sample_annotation, instance) are filtered while they are
// parsed, so a trainval scene costs its own records, not the whole table.
#pragma once

#include <Eigen/Core>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/labels/concepts.hpp"
#include "mapbarber/memory/booking.hpp"

namespace mapbarber::datasets::nuscenes {

using json = nlohmann::ordered_json;

inline constexpr const char* kLidar = "LIDAR_TOP";
inline constexpr const char* kCatchAll = "static.other";
// The 32 lidarseg categories in the order of their index (nuscenes-devkit utils/color_map.py).
const std::vector<std::string>& official();

struct Found {
    std::filesystem::path root;
    std::vector<std::string> parts;  // "version/scene"
};
std::optional<Found> find(const std::filesystem::path& folder);
std::unique_ptr<frames::Sequence> load(const std::filesystem::path& root, const std::string& part);

// Classes numbered by the lidarseg category index (0, "noise", stays unlabeled); else by name order from 1.
labels::ClassList class_list(const json& categories);

class NuScenesSequence : public frames::Sequence {
public:
    NuScenesSequence(const std::filesystem::path& root, const std::string& part);

    std::optional<labels::ClassList> dataset_classes() const override;
    bool has_ground_truth(std::size_t index) const override;
    std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const override;
    // The work folder's label file, else panoptic (class and instance), else lidarseg, else none.
    io::Labels labels(std::size_t index) const override;
    bool has_labels(std::size_t index) const override;

    const std::filesystem::path& root() const noexcept { return root_; }
    const std::string& version() const noexcept { return version_; }
    const json& scene() const noexcept { return scene_; }
    const std::vector<json>& samples() const noexcept { return samples_; }
    const std::vector<json>& sample_data() const noexcept { return sample_data_; }
    const json& ego_pose(const std::string& token) const { return ego_poses_.at(token); }
    const json& calibrated_sensor(const std::string& token) const { return calibrated_sensors_.at(token); }
    const Eigen::Matrix4d& global_pose(std::size_t index) const { return globals_[index]; }
    // Whole small tables (attribute, visibility, sensor, log, map, category), as the dataset has them.
    const json& table(const std::string& name) const;
    // lidarseg / panoptic file of a frame, when the dataset has one.
    std::optional<std::filesystem::path> point_file(std::size_t index, const std::string& kind) const;

private:
    std::filesystem::path root_;
    std::string version_, part_;
    json scene_;
    std::vector<json> samples_, sample_data_;
    std::unordered_map<std::string, json> ego_poses_, calibrated_sensors_, categories_, instances_;
    std::map<std::string, json> tables_;
    std::vector<Eigen::Matrix4d> globals_;
    std::unordered_map<std::string, std::vector<json>> annotations_;  // by sample token
    std::unordered_map<std::string, std::uint32_t> numbers_;          // instance token -> object number
    std::unordered_map<std::string, std::map<std::string, std::filesystem::path>> point_files_;
    memory::Booking booked_;  // the records kept (an estimate: three times their JSON text)
};

// Collects the frames of a sequence and writes them as a nuScenes dataset (LIDAR_TOP keyframes): points, lidarseg
// and panoptic files are written as frames come (only their records stay in memory); the tables at finish().
// Classes are written as the official category of the same kind (car -> vehicle.car); a class without one becomes
// static.other and is listed in renamed(). Map images of a nuScenes source are linked or copied along.
class Writer {
public:
    Writer(std::filesystem::path folder, const labels::ClassList& classes, const frames::Sequence* sequence = nullptr,
           std::string scene_name = "");
    // One frame: points (sensor frame, 3 doubles a point) with the fields of `table` (intensity, ring; may be null),
    // labels, boxes (sensor frame) and the pose relative to the first frame.
    void add(std::size_t index, const std::string& name, std::span<const double> xyz, const io::RecordTable* table,
             std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst, const std::vector<labels::Box>& boxes,
             const Eigen::Matrix4d& pose);
    // Writes the tables; returns (frames, annotations).
    std::pair<std::size_t, std::size_t> finish();

    const std::set<std::string>& renamed() const noexcept { return renamed_; }
    std::size_t unmapped() const noexcept { return unmapped_; }

private:
    const json& category(std::uint16_t number);
    json annotation(const labels::Box& box, const std::string& sample_token, const Eigen::Matrix4d& to_global,
                    std::span<const float> cloud, std::size_t order, std::size_t number);
    void copy(const std::string& relative) const;

    std::filesystem::path folder_;
    const labels::ClassList& classes_;
    const NuScenesSequence* source_ = nullptr;
    std::string version_, scene_name_;
    std::vector<json> categories_;
    std::map<std::uint16_t, std::size_t> class_category_;
    std::set<std::string> renamed_;
    std::size_t unmapped_ = 0, frames_ = 0;
    json sensor_;
    // records gathered frame by frame
    std::vector<json> ego_poses_, calibrated_, data_, lidarseg_, panoptic_, annotations_;
    std::set<std::string> pose_seen_, calib_seen_;
    std::vector<std::pair<std::string, json>> samples_;  // (token, timestamp)
    std::vector<std::pair<std::string, std::vector<std::size_t>>> instances_;
};

}  // namespace mapbarber::datasets::nuscenes
