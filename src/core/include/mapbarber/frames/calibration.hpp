// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// KITTI camera calibration in the object layout (frames.kitti_calibration and kitti.read_calibration /
// write_calibration of the Python version).
#pragma once

#include <Eigen/Core>
#include <array>
#include <filesystem>
#include <optional>

namespace mapbarber::frames {

using Matrix34 = Eigen::Matrix<double, 3, 4>;

struct KittiCalibration {
    std::array<Matrix34, 4> P;         // rectified projections of cameras 0..3
    Eigen::Matrix3d R0_rect;
    Matrix34 velo_to_cam;              // Tr_velo_to_cam
    std::optional<Matrix34> imu_to_velo;
    std::optional<std::array<double, 2>> s_rect_02;  // size of the left colour image, from a raw recording
};

// Identity projections and the usual axes (camera x = -LiDAR y, y = -z, z = x): the stand-in without files.
KittiCalibration default_calibration();
// From a KITTI raw recording (calib_velo_to_cam.txt, calib_cam_to_cam.txt, calib_imu_to_velo.txt in `folder` or one
// up) or a KITTI odometry calib.txt; the stand-in when there is neither.
KittiCalibration recording_calibration(const std::filesystem::path& folder);
// A KITTI object or tracking calibration file ('R0_rect: …' or 'R_rect …', 'Tr_velo_cam …').
KittiCalibration read_calibration_file(const std::filesystem::path& path);
void write_calibration_file(const std::filesystem::path& path, const KittiCalibration& calib);

bool has_camera(const KittiCalibration& calib);
// 4x4 LiDAR -> rectified camera (R0_rect · Tr_velo_to_cam).
Eigen::Matrix4d rectified(const KittiCalibration& calib);

}  // namespace mapbarber::frames
