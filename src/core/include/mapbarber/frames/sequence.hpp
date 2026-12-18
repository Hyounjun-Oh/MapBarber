// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// A folder of LiDAR frames with their poses (frames.Sequence of the Python version), for the plain layouts:
// KITTI odometry / SemanticKITTI (velodyne/), KITTI raw (velodyne_points/data/) and any folder of scans.
//
// Frames are not read when the sequence opens. Raw .bin scans are mapped on demand (scan()), so a whole
// drive costs no memory until something copies points out of it.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "mapbarber/frames/calibration.hpp"
#include "mapbarber/frames/poses.hpp"
#include "mapbarber/io/kitti_scan.hpp"
#include "mapbarber/io/record_table.hpp"
#include "mapbarber/labels/concepts.hpp"

namespace mapbarber::frames {

enum class Layout { Kitti, KittiRaw, Folder, KittiObject, KittiTracking, NuScenes, Argoverse2 };
std::string_view layout_name(Layout layout) noexcept;  // as the Python version names it ("kitti raw", …)

// Benchmark datasets (datasets/) derive from it and fill in the dataset hooks.
class Sequence {
public:
    // Throws std::runtime_error when the folder holds no frames or its pose file does not fit them.
    explicit Sequence(const std::filesystem::path& folder);
    virtual ~Sequence() = default;
    Sequence(const Sequence&) = delete;
    Sequence& operator=(const Sequence&) = delete;

    std::size_t size() const noexcept { return paths_.size(); }
    const std::vector<std::string>& names() const noexcept { return names_; }
    const std::vector<std::filesystem::path>& paths() const noexcept { return paths_; }
    const std::filesystem::path& folder() const noexcept { return folder_; }
    const std::filesystem::path& scan_folder() const noexcept { return scan_folder_; }
    const std::filesystem::path& work_folder() const noexcept { return work_folder_; }
    Layout layout() const noexcept { return layout_; }

    const std::optional<Poses>& poses() const noexcept { return poses_; }
    const std::string& pose_source() const noexcept { return pose_source_; }
    // Take poses from a file: matched by time when both the poses and the frame names carry one, else in order.
    void use_poses(const std::filesystem::path& path);
    void drop_poses() noexcept { poses_.reset(), pose_source_.clear(); }

    // Where a frame's labels are kept: the dataset's labels/ folder for .bin scans, else beside the frame.
    virtual std::filesystem::path label_path(std::size_t index) const;
    std::filesystem::path box_path(std::size_t index) const;
    std::filesystem::path class_file() const { return work_folder_ / "labels.yaml"; }

    bool is_raw_scan(std::size_t index) const;
    io::KittiScan scan(std::size_t index) const;           // a raw .bin frame, mapped (no copy)
    virtual io::RecordTable load(std::size_t index) const;  // any frame, read into records

    // ---- dataset hooks
    const std::string& dataset() const noexcept { return dataset_; }  // empty for a plain folder
    const std::string& title() const noexcept { return title_; }
    // The camera calibration of the recording, or of one frame.
    virtual KittiCalibration kitti_calibration(std::optional<std::size_t> index = std::nullopt) const;
    virtual std::optional<labels::ClassList> dataset_classes() const { return std::nullopt; }
    // Boxes the dataset holds for a frame (sensor frame); `resolve` turns its class names into numbers.
    virtual std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const;
    // Rows of the dataset's own label file that are not boxes (KITTI DontCare), to write back.
    virtual std::vector<std::vector<std::string>> kept_rows(std::size_t index) const;
    virtual std::optional<std::array<int, 2>> image_size(std::size_t index) const;
    // The colour photo taken with a frame (KITTI: camera 2's), when the dataset has photos.
    virtual std::optional<std::filesystem::path> image_path(std::size_t index) const;
    // Whether ground_truth() may give boxes for a frame (without reading them, where the dataset can tell).
    virtual bool has_ground_truth(std::size_t index) const;
    // Class and object per point of a frame: its label file, else fields of the frame itself, else none.
    virtual io::Labels labels(std::size_t index) const;
    // False when labels() could only give zeros, so that nothing needs to be read to know it.
    virtual bool has_labels(std::size_t index) const;

protected:
    Sequence() = default;  // for datasets that list their frames themselves
    void list_frames(const std::filesystem::path& scan_folder);
    std::optional<Poses> gnss() const;
    std::string dataset_, title_;
    std::filesystem::path folder_, scan_folder_, work_folder_;
    std::vector<std::filesystem::path> paths_;
    std::vector<std::string> names_;
    Layout layout_ = Layout::Folder;
    std::optional<Poses> poses_;
    std::string pose_source_;
};

}  // namespace mapbarber::frames
