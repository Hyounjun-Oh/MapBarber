// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/view/camera.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>

namespace mapbarber::view {

namespace {
constexpr double kRadian = 0.017453292519943295;
constexpr double kOrbit = 200.0;     // degrees for a drag across the whole view (VTK: 20 x its motion factor of 10)
constexpr double kNearShare = 5e-4;  // the near plane is never closer than this share of the far one (24-bit depth)

Eigen::Vector3d turned(const Eigen::Vector3d& v, const Eigen::Vector3d& axis, double degrees) {
    return Eigen::AngleAxisd(degrees * kRadian, axis.normalized()) * v;
}
}  // namespace

Bounds Bounds::carried(const Eigen::Matrix4d& pose) const noexcept {
    Bounds out;
    if (empty()) return out;
    for (int corner = 0; corner < 8; ++corner) {
        const Eigen::Vector3d p(corner & 1 ? high[0] : low[0], corner & 2 ? high[1] : low[1], corner & 4 ? high[2] : low[2]);
        out.add(pose.block<3, 3>(0, 0) * p + pose.block<3, 1>(0, 3));
    }
    return out;
}

Eigen::Vector3d Camera::right() const { return forward().cross(up_).normalized(); }

void Camera::place(const Eigen::Vector3d& eye, const Eigen::Vector3d& focus, const Eigen::Vector3d& up) {
    eye_ = eye, focus_ = focus, up_ = up.normalized();
    if (distance() < 1e-9) eye_ = focus_ - Eigen::Vector3d(0, 1e-3, 0);
    if (forward().cross(up_).norm() < 1e-9) up_ = std::abs(forward()[2]) < 0.9 ? Eigen::Vector3d::UnitZ() : Eigen::Vector3d::UnitY();
}

void Camera::look_from(const Eigen::Vector3d& direction, const Eigen::Vector3d& up, const Bounds& bounds, double aspect) {
    const Eigen::Vector3d centre = bounds.empty() ? Eigen::Vector3d(Eigen::Vector3d::Zero()) : bounds.centre();
    const double radius = std::max(bounds.radius(), 0.5);
    double half = angle * kRadian / 2;
    if (aspect < 1) half = std::atan(std::tan(half) * aspect);  // a narrow view: fit the width
    place(centre + direction.normalized() * (radius / std::sin(half)), centre, up);
}

void Camera::orbit(double dx, double dy, double width, double height) {
    const Eigen::Vector3d side = right();
    Eigen::Vector3d arm = eye_ - focus_;
    arm = turned(arm, up_, -dx / std::max(width, 1.0) * kOrbit);
    const Eigen::Vector3d tilt = turned(side, up_, -dx / std::max(width, 1.0) * kOrbit);
    arm = turned(arm, tilt, -dy / std::max(height, 1.0) * kOrbit);
    const Eigen::Vector3d up = tilt.cross(-arm.normalized()).normalized();  // up stays square to the view
    eye_ = focus_ + arm, up_ = up;
}

void Camera::pan(double dx, double dy, double height) {
    const double step = pixel_size(height);
    const Eigen::Vector3d side = right(), above = side.cross(forward());
    const Eigen::Vector3d move = (-dx * side + dy * above) * step;
    eye_ += move, focus_ += move;
}

void Camera::zoom(double factor) {
    if (!(factor > 0)) return;
    eye_ = focus_ + (eye_ - focus_) / factor;
    if (distance() < 1e-4) eye_ = focus_ - forward() * 1e-4;
}

void Camera::carry(const Eigen::Matrix4d& moved) {
    const Eigen::Matrix3d turn = moved.block<3, 3>(0, 0);
    const Eigen::Vector3d shift = moved.block<3, 1>(0, 3);
    eye_ = turn * eye_ + shift, focus_ = turn * focus_ + shift, up_ = turn * up_;
}

Eigen::Matrix4d Camera::view() const {
    const Eigen::Vector3d side = right(), ahead = forward(), above = side.cross(ahead);
    Eigen::Matrix4d out = Eigen::Matrix4d::Identity();
    out.block<1, 3>(0, 0) = side.transpose(), out.block<1, 3>(1, 0) = above.transpose(), out.block<1, 3>(2, 0) = -ahead.transpose();
    out(0, 3) = -side.dot(eye_), out(1, 3) = -above.dot(eye_), out(2, 3) = ahead.dot(eye_);
    return out;
}

Eigen::Matrix4d Camera::projection(double aspect, const Eigen::Vector3d& centre, double radius) const {
    const double depth = (centre - eye_).dot(forward());
    const double far = std::max(depth + radius, 1e-3) * 1.01;
    const double near = std::max((depth - radius) * 0.99, far * kNearShare);
    const double f = 1.0 / std::tan(angle * kRadian / 2);
    Eigen::Matrix4d out = Eigen::Matrix4d::Zero();
    out(0, 0) = f / std::max(aspect, 1e-6), out(1, 1) = f;
    out(2, 2) = (far + near) / (near - far), out(2, 3) = 2 * far * near / (near - far), out(3, 2) = -1;
    return out;
}

double Camera::pixel_size(double height) const { return distance() * 2.0 * std::tan(angle * kRadian / 2.0) / std::max(height, 1.0); }
double Camera::pixel_angle(double height) const { return angle * kRadian / std::max(height, 1.0); }

Ray Camera::ray(double x, double y, double width, double height) const {
    const double t = std::tan(angle * kRadian / 2);
    const Eigen::Vector3d side = right(), ahead = forward(), above = side.cross(ahead);
    const double u = (2 * x / width - 1) * t * width / height, v = (1 - 2 * y / height) * t;
    return {eye_, (ahead + u * side + v * above).normalized()};
}

std::optional<Eigen::Vector2d> Camera::project(const Eigen::Vector3d& world, double width, double height) const {
    const Eigen::Vector3d offset = world - eye_, side = right(), ahead = forward(), above = side.cross(ahead);
    const double depth = offset.dot(ahead);
    if (depth <= 1e-9) return std::nullopt;
    const double f = height / 2 / std::tan(angle * kRadian / 2);
    return Eigen::Vector2d(width / 2 + offset.dot(side) / depth * f, height / 2 - offset.dot(above) / depth * f);
}

}  // namespace mapbarber::view
