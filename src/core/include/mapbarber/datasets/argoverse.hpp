// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Argoverse 2 Sensor logs (argoverse.py of the Python version).
//
// A log folder holds `sensors/lidar/<timestamp_ns>.feather` (x y z as float16 and intensity, in the ego frame),
// `annotations.feather` (one cuboid per row: timestamp_ns, track_uuid, category, length_m width_m height_m,
// quaternion qw qx qy qz and centre tx_m ty_m tz_m in the ego frame) and `city_SE3_egovehicle.feather` (the ego pose
// at each sweep). The ego frame is the frame of the points, so boxes need no other transform. Read only.
#pragma once

#include <Eigen/Core>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/io/feather.hpp"
#include "mapbarber/labels/class_list.hpp"

namespace mapbarber::datasets::argoverse {

// The 30 categories of the Sensor dataset; classes are numbered in this order from 1.
const std::vector<std::string>& categories();
labels::ClassList class_list();

struct Found {
    std::filesystem::path root;
    std::vector<std::string> parts;  // log folder names
    std::optional<std::string> chosen;
};
// One log, or a split folder of logs; nullopt for anything else.
std::optional<Found> find(const std::filesystem::path& folder);
std::unique_ptr<frames::Sequence> load(const std::filesystem::path& root, const std::string& part);

class ArgoverseSequence : public frames::Sequence {
public:
    explicit ArgoverseSequence(const std::filesystem::path& folder);

    io::RecordTable load(std::size_t index) const override;  // x y z intensity laser_number, float32
    std::optional<labels::ClassList> dataset_classes() const override { return class_list(); }
    std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const override;
    std::filesystem::path label_path(std::size_t index) const override;  // work folder labels/<timestamp>.label
    bool has_labels(std::size_t index) const override;

    const Eigen::Matrix4d& global_pose(std::size_t index) const { return globals_[index]; }

private:
    std::vector<Eigen::Matrix4d> globals_;
    std::optional<io::FeatherTable> annotations_;
    std::map<std::string, std::uint32_t> numbers_;  // track_uuid -> object number, in order of first appearance
};

}  // namespace mapbarber::datasets::argoverse
