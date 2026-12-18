// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Sensor poses of frame sequences, read the way the Python version's frames.py reads them.
#pragma once

#include <Eigen/Core>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::frames {

using Pose = Eigen::Matrix4d;
using Poses = std::vector<Pose, Eigen::aligned_allocator<Pose>>;

struct PoseFile {
    Poses poses;
    std::optional<std::vector<double>> times;  // when the file gives a time per pose
};

// Rows of 12 numbers (a 3x4 matrix; with a KITTI calib.txt holding `Tr`, the camera frame is turned into the
// LiDAR frame), 16 numbers (4x4), 7 or 8 numbers ([time] x y z qx qy qz qw), or columns named by a header line
// (time, x y z, and qx qy qz qw or roll pitch yaw in radians). Throws std::runtime_error.
PoseFile read_poses(const std::filesystem::path& path, const std::filesystem::path& calibration = {});

// Poses at the wanted times: positions linearly, rotations along the shortest arc between neighbours.
Poses interpolate(const Poses& poses, const std::vector<double>& times, const std::vector<double>& wanted);

// GPS/IMU rows (lat, lon in degrees, alt in metres, roll, pitch, yaw in radians) on a local Mercator map
// scaled at the first latitude; the first pose is the origin.
Poses gnss_poses(const std::vector<std::vector<double>>& rows);

// A calibration file with 'R: 9 numbers' and 'T: 3 numbers' lines, or nothing.
std::optional<Pose> read_rigid(const std::filesystem::path& path);
// The `Tr:` line of a KITTI odometry calib.txt, or nothing.
std::optional<Pose> lidar_to_camera(const std::filesystem::path& path);

// Time in seconds written in a file name (seconds, or milli-, micro- or nanoseconds), or nothing.
std::optional<double> name_time(std::string_view name);
// Sort order that puts frame_2 before frame_10.
bool natural_less(std::string_view a, std::string_view b);

Eigen::Matrix3d rotation_from_quaternion(double qx, double qy, double qz, double qw);
Eigen::Matrix3d rotation_from_rpy(double roll, double pitch, double yaw);

}  // namespace mapbarber::frames
