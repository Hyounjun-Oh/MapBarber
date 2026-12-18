// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Benchmark layouts (export.py of the Python version): a SemanticKITTI sequence folder and the OpenPCDet custom
// dataset files.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mapbarber/frames/poses.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/labels/class_list.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::exporting {

// semantic-kitti.yaml: labels, colours, share of points per class, learning maps (ignored classes map to 0).
std::string class_config(const labels::ClassList& classes, const std::map<std::uint16_t, std::size_t>& counts = {});

// velodyne/*.bin, labels/*.label (class low 16 bits, object high 16), poses.txt + identity calib.txt, the yaml.
class SemanticKittiWriter {
public:
    explicit SemanticKittiWriter(std::filesystem::path folder);
    // xyz: 3 doubles a point (sensor frame); intensity may be empty.
    void add(const std::string& name, std::span<const double> xyz, std::span<const float> intensity,
             std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst);
    // Returns the number of frames written.
    std::size_t finish(const labels::ClassList& classes, const std::optional<frames::Poses>& poses);

private:
    std::filesystem::path folder_;
    std::map<std::uint16_t, std::size_t> counts_;
    std::size_t written_ = 0;
};

// x y z intensity as float32, 4 a point (a KITTI .bin scan); intensity 0 when none. Booked as scratch.
memory::Buffer<float> kitti_scan(std::span<const double> xyz, std::span<const float> intensity);
// points/<frame>.npy: float32 N x 4, x y z intensity (0 when none).
void pcdet_points(const std::filesystem::path& path, std::span<const double> xyz, std::span<const float> intensity);
// labels/<frame>.txt: x y z dx dy dz heading class, LiDAR frame, box centre.
void pcdet_boxes(const std::filesystem::path& path, const std::vector<labels::Box>& boxes, const labels::ClassList& classes);

}  // namespace mapbarber::exporting
