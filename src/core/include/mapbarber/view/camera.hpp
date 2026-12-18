// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The camera of the 3D view, without any graphics library: orbit, pan and zoom as in the Python version (VTK's
// trackball), fitting to bounds, and the way between screen and world. World coordinates are doubles; only the
// product of camera and frame pose is ever turned into float32, so distant scenes do not shake.
#pragma once

#include <Eigen/Core>
#include <array>
#include <optional>

namespace mapbarber::view {

struct Bounds {
    Eigen::Vector3d low = Eigen::Vector3d::Constant(INFINITY), high = Eigen::Vector3d::Constant(-INFINITY);
    bool empty() const noexcept { return !(low.array() <= high.array()).all(); }
    void add(const Eigen::Vector3d& p) noexcept { low = low.cwiseMin(p), high = high.cwiseMax(p); }
    void add(const Bounds& other) noexcept { low = low.cwiseMin(other.low), high = high.cwiseMax(other.high); }
    Eigen::Vector3d centre() const noexcept { return (low + high) / 2; }
    double radius() const noexcept { return empty() ? 0.0 : (high - low).norm() / 2; }
    // The bounds of this box carried by a pose.
    Bounds carried(const Eigen::Matrix4d& pose) const noexcept;
};

struct Ray {
    Eigen::Vector3d origin, direction;  // unit direction
};

class Camera {
public:
    double angle = 30.0;  // vertical field of view, degrees

    const Eigen::Vector3d& eye() const noexcept { return eye_; }
    const Eigen::Vector3d& focus() const noexcept { return focus_; }
    const Eigen::Vector3d& up() const noexcept { return up_; }
    double distance() const noexcept { return (focus_ - eye_).norm(); }
    Eigen::Vector3d forward() const noexcept { return (focus_ - eye_).normalized(); }

    void place(const Eigen::Vector3d& eye, const Eigen::Vector3d& focus, const Eigen::Vector3d& up);
    // See all of `bounds` from `direction` (from the centre towards the eye).
    void look_from(const Eigen::Vector3d& direction, const Eigen::Vector3d& up, const Bounds& bounds, double aspect);

    // Mouse movements in pixels, y downwards, on a view of the given size.
    void orbit(double dx, double dy, double width, double height);
    void pan(double dx, double dy, double height);
    void zoom(double factor);                      // > 1: closer
    void carry(const Eigen::Matrix4d& moved);      // keep what the view is fixed to where it is on screen

    Eigen::Matrix4d view() const;                  // world -> camera (looking along -z)
    // Clipping planes just around a sphere that holds everything drawn.
    Eigen::Matrix4d projection(double aspect, const Eigen::Vector3d& centre, double radius) const;

    // World length one pixel covers at the point looked at, and the angle of one pixel (radians).
    double pixel_size(double height) const;
    double pixel_angle(double height) const;
    // The ray through a pixel (x right, y down) and the pixel a world point falls on (nothing behind the eye).
    Ray ray(double x, double y, double width, double height) const;
    std::optional<Eigen::Vector2d> project(const Eigen::Vector3d& world, double width, double height) const;

private:
    Eigen::Vector3d right() const;
    Eigen::Vector3d eye_{1, -1, 0.8}, focus_{0, 0, 0}, up_{0, 0, 1};
};

}  // namespace mapbarber::view
