// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// A KITTI / SemanticKITTI LiDAR scan (`velodyne/*.bin`: float32 x y z intensity per point) viewed in place.
//
// The Python version reads each frame into a float64 array plus a record array (44 bytes a point); here the
// points are the file's own bytes, mapped, until something needs to change them.
#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

#include "mapbarber/memory/mapped_file.hpp"

namespace mapbarber::io {

struct KittiPoint {
    float x, y, z, intensity;
};
static_assert(sizeof(KittiPoint) == 16, "KITTI scans are four float32 per point");

class KittiScan {
public:
    // Throws std::system_error (cannot read) or std::runtime_error (size is not a whole number of points).
    static KittiScan open(const std::filesystem::path& path);

    std::span<const KittiPoint> points() const noexcept { return points_; }
    std::size_t size() const noexcept { return points_.size(); }
    void let_go() const noexcept { file_.let_go(); }  // see MappedFile

private:
    memory::MappedFile file_;
    std::span<const KittiPoint> points_;
};

}  // namespace mapbarber::io
