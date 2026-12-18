// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// KITTI 3D object, KITTI tracking and KITTI raw tracklets: boxes, label files and sequences (kitti.py of the
// Python version). KITTI boxes live in the rectified camera frame (bottom centre, h w l, rotation_y about camera y);
// MapBarber boxes in the LiDAR frame (geometric centre, l w h, yaw about z).
#pragma once

#include <Eigen/Core>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mapbarber/frames/sequence.hpp"

namespace mapbarber::datasets::kitti {

using Row = std::vector<std::string>;  // the tokens of one label line

labels::ClassList class_list();  // Car, Van, Truck, Pedestrian, Person_sitting, Cyclist, Tram, Misc

struct Geometry {
    std::array<double, 3> center, size;
    double yaw;
};
Geometry from_camera(double h, double w, double l, double x, double y, double z, double ry, const Eigen::Matrix4d& link);
std::array<double, 7> to_camera(const labels::Box& box, const Eigen::Matrix4d& link);  // h w l x y z rotation_y

std::array<int, 2> image_size(const frames::KittiCalibration& calib, std::optional<std::array<int, 2>> size = std::nullopt);
// Left, top, right, bottom of a box seen through P2, clipped to the image; nothing when no part is in view.
std::optional<std::array<double, 4>> image_box(const labels::Box& box, const Eigen::Matrix4d& link,
                                               const frames::KittiCalibration& calib, std::optional<std::array<int, 2>> size = std::nullopt);
std::optional<std::array<int, 2>> png_size(const std::filesystem::path& path);

std::vector<Row> read_rows(const std::filesystem::path& path);
// Boxes from object-layout rows; `tracks` gives each row's track id. DontCare rows are left out.
std::vector<labels::Box> boxes_from(const std::vector<Row>& rows, const Eigen::Matrix4d& link, labels::Resolver& resolve,
                                    const std::vector<int>* tracks = nullptr);

void write_objects(const std::filesystem::path& path, const std::vector<labels::Box>& boxes, const labels::ClassList& classes,
                   const std::optional<frames::KittiCalibration>& calib = std::nullopt, const std::vector<Row>& kept = {},
                   std::optional<std::array<int, 2>> size = std::nullopt);
void write_tracking(const std::filesystem::path& path, const std::vector<std::pair<int, labels::Box>>& rows,
                    const labels::ClassList& classes, const std::optional<frames::KittiCalibration>& calib = std::nullopt,
                    const std::vector<std::pair<int, Row>>& kept = {}, std::optional<std::array<int, 2>> size = std::nullopt);

struct Tracklet {
    std::string type;
    std::array<double, 3> hwl;
    int first_frame;
    std::vector<std::vector<std::pair<std::string, std::string>>> poses;  // field name -> text, in file order
};
std::vector<Tracklet> read_tracklets(const std::filesystem::path& path);
void write_tracklets(const std::filesystem::path& path, const std::vector<std::pair<int, labels::Box>>& rows,
                     const labels::ClassList& classes);

// ---- sequences

struct Found {
    std::filesystem::path root;
    std::vector<std::string> parts;
    std::optional<std::string> chosen;
};
std::optional<Found> find(const std::filesystem::path& folder);
std::unique_ptr<frames::Sequence> load(const std::filesystem::path& root, const std::optional<std::string>& part);

class ObjectSequence : public frames::Sequence {
public:
    explicit ObjectSequence(const std::filesystem::path& root);
    std::optional<labels::ClassList> dataset_classes() const override { return class_list(); }
    frames::KittiCalibration kitti_calibration(std::optional<std::size_t> index = std::nullopt) const override;
    std::optional<std::array<int, 2>> image_size(std::size_t index) const override;
    std::optional<std::filesystem::path> image_path(std::size_t index) const override;
    bool has_ground_truth(std::size_t index) const override;
    std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const override;
    std::vector<Row> kept_rows(std::size_t index) const override;
};

class TrackingSequence : public frames::Sequence {
public:
    TrackingSequence(const std::filesystem::path& root, const std::string& part);
    const std::filesystem::path& root() const noexcept { return root_; }
    const std::string& part() const noexcept { return part_; }
    std::optional<labels::ClassList> dataset_classes() const override { return class_list(); }
    frames::KittiCalibration kitti_calibration(std::optional<std::size_t> index = std::nullopt) const override;
    std::optional<std::array<int, 2>> image_size(std::size_t index) const override;
    std::optional<std::filesystem::path> image_path(std::size_t index) const override;
    bool has_ground_truth(std::size_t index) const override;
    std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const override;
    std::vector<Row> kept_rows(std::size_t index) const override;

private:
    const std::vector<Row>& frame_rows(std::size_t index) const;
    std::filesystem::path root_;
    std::string part_;
    frames::KittiCalibration calib_;
    mutable std::optional<std::vector<std::vector<Row>>> rows_;
};

class RawSequence : public frames::Sequence {
public:
    explicit RawSequence(const std::filesystem::path& folder);
    std::optional<std::array<int, 2>> image_size(std::size_t index) const override;
    std::optional<std::filesystem::path> image_path(std::size_t index) const override;
    bool has_ground_truth(std::size_t index) const override;
    std::vector<labels::Box> ground_truth(std::size_t index, labels::Resolver& resolve) const override;

private:
    mutable std::optional<std::vector<Tracklet>> tracklets_;
};

}  // namespace mapbarber::datasets::kitti
