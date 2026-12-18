// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The camera of the 3D view and the document model, without a window.
#include <catch2/catch_test_macros.hpp>

#include <Eigen/Dense>

#include <cmath>
#include <filesystem>
#include <fstream>

#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/session/document.hpp"
#include "mapbarber/view/camera.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using Eigen::Vector3d;

namespace {
const fs::path kGolden = MAPBARBER_GOLDEN_DIR;
bool close(const Vector3d& a, const Vector3d& b, double tolerance = 1e-9) { return (a - b).norm() < tolerance; }
}  // namespace

TEST_CASE("the camera fits bounds, and screen and world agree") {
    view::Bounds bounds;
    bounds.add(Vector3d(-10, -4, 0)), bounds.add(Vector3d(30, 8, 5));
    for (const double aspect : {1.6, 0.5}) {
        view::Camera camera;
        camera.look_from({1, -1, 0.8}, {0, 0, 1}, bounds, aspect);
        const double height = 800, width = height * aspect;
        CHECK(close(camera.focus(), bounds.centre()));
        const Eigen::Matrix4d clip = camera.projection(aspect, bounds.centre(), bounds.radius()) * camera.view();
        for (int corner = 0; corner < 8; ++corner) {
            const Vector3d p(corner & 1 ? 30 : -10, corner & 2 ? 8 : -4, corner & 4 ? 5 : 0);
            const auto pixel = camera.project(p, width, height);
            REQUIRE(pixel);
            CHECK(((*pixel)[0] >= 0 && (*pixel)[0] <= width && (*pixel)[1] >= 0 && (*pixel)[1] <= height));
            const Eigen::Vector4d h = clip * p.homogeneous();  // what the graphics card will do with it
            CHECK(std::abs((h[0] / h[3] + 1) / 2 * width - (*pixel)[0]) < 1e-6);
            CHECK(std::abs((1 - h[1] / h[3]) / 2 * height - (*pixel)[1]) < 1e-6);
            CHECK((h[2] / h[3] > -1 && h[2] / h[3] < 1));  // between the clipping planes
            const auto ray = camera.ray((*pixel)[0], (*pixel)[1], width, height);
            CHECK((p - ray.origin).cross(ray.direction).norm() < 1e-6);  // the ray goes back through the point
        }
    }
}

TEST_CASE("orbit, pan, zoom and carry keep what they should") {
    view::Camera camera;
    camera.place({10, 0, 5}, {0, 0, 0}, {0, 0, 1});
    const double far = camera.distance();
    for (int step = 0; step < 50; ++step) camera.orbit(13, -7, 800, 600);
    CHECK(std::abs(camera.distance() - far) < 1e-9);
    CHECK(close(camera.focus(), {0, 0, 0}));
    CHECK(std::abs(camera.up().norm() - 1) < 1e-9);
    CHECK(std::abs(camera.up().dot(camera.forward())) < 1e-9);
    view::Camera side;
    side.place({0, -10, 0}, {0, 0, 0}, {0, 0, 1});
    side.orbit(80, 0, 800, 600);  // a tenth of the width: 20 degrees, the scene turning with the mouse
    CHECK(std::abs(std::atan2(-side.eye()[0], -side.eye()[1]) - 20 * M_PI / 180) < 1e-9);

    side.place({0, -10, 0}, {0, 0, 0}, {0, 0, 1});
    const auto before = *side.project({1, 0, 2}, 800, 600);
    side.pan(30, 45, 600);  // a point at the depth looked at follows the mouse
    const auto after = *side.project({1, 0, 2}, 800, 600);
    CHECK(std::abs(after[0] - before[0] - 30) < 1e-6);
    CHECK(std::abs(after[1] - before[1] - 45) < 1e-6);
    const double size = side.pixel_size(600);
    side.zoom(2);
    CHECK(std::abs(side.pixel_size(600) - size / 2) < 1e-12);
    for (int i = 0; i < 200; ++i) side.zoom(2);
    CHECK(side.distance() > 0);
    CHECK(side.forward().allFinite());
    CHECK_FALSE(side.project(side.eye() - side.forward(), 800, 600));  // behind the eye

    Eigen::Matrix4d moved = Eigen::Matrix4d::Identity();
    moved.block<3, 3>(0, 0) = Eigen::AngleAxisd(0.7, Vector3d::UnitZ()).toRotationMatrix();
    moved.block<3, 1>(0, 3) = Vector3d(5, -2, 1);
    camera.place({10, 0, 5}, {0, 0, 0}, {0, 0, 1});
    const Vector3d p(1, 2, 3);
    const auto fixed = *camera.project(p, 800, 600);
    camera.carry(moved);
    CHECK((*camera.project((moved * p.homogeneous()).head<3>(), 800, 600) - fixed).norm() < 1e-9);
}

TEST_CASE("documents show frames without copying raw scans") {
    const auto before = memory::Ledger::instance().total();
    {
        const auto street = session::Document::open((kGolden / "tracking" / "street").string());
        CHECK(street->size() == 16);
        CHECK(street->sequence() != nullptr);
        CHECK((street->has_intensity() && !street->has_rgb()));
        const auto& first = street->frame(0);
        CHECK(first.scan.has_value());
        CHECK(first.own.empty());
        CHECK(first.labels.size() == first.points().size());
        CHECK(first.boxes.size() == 3);
        CHECK((street->labeled(0) && street->labeled(5) && !street->labeled(1)));
        CHECK(street->frame(1).labels.empty());  // no label file: nothing is made up
        // only the labels of the first frame are memory of our own
        CHECK(memory::Ledger::instance().total() - before == first.labels.bytes());
        const auto [low, high] = street->height_range({0, 1, 2});
        CHECK((low < 0.1 && low > -1 && high > 4 && high < 13));
        view::Bounds world;
        for (std::size_t i = 0; i < 3; ++i) world.add(street->frame(i).bounds.carried(street->frame(i).pose));
        CHECK((world.low[0] < -20 && world.high[0] > 40));
        street->forget(0);
        CHECK(memory::Ledger::instance().total() == before);
    }
    {  // far coordinates keep their precision around an origin
        const fs::path path = fs::temp_directory_path() / "mapbarber_far_test.xyz";
        std::ofstream(path) << "450000.125 5400000.25 100.5\n450001.375 5400002.75 101.25\n";
        const auto far = session::Document::open(path.string());
        const auto& frame = far->frame(0);
        const Eigen::Vector4d p(frame.points()[1].x, frame.points()[1].y, frame.points()[1].z, 1);
        CHECK(close((frame.points_pose() * p).head<3>(), {450001.375, 5400002.75, 101.25}, 1e-4));
        CHECK(close(frame.bounds.high, {450001.375, 5400002.75, 101.25}, 1e-4));
        fs::remove(path);
    }
    {  // colours of a file, and what cannot be shown
        const auto dots = session::Document::open((kGolden / "nuscenes" / "nuscenes").string());
        CHECK(dots->size() == 2);
        CHECK_FALSE(dots->frame(0).scan.has_value());
        CHECK(dots->frame(0).labels.size() == 300);
        CHECK(dots->has_intensity());
    }
    CHECK_THROWS(session::Document::open((kGolden / "nothing.pcd").string()));
    CHECK(memory::Ledger::instance().total() == before);
}
