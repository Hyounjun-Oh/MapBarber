// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Frame sequences and poses against tests/golden/frames, made by the Python version.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "mapbarber/frames/sequence.hpp"
#include "mapbarber/memory/ledger.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;

namespace {
const fs::path kFrames = fs::path(MAPBARBER_GOLDEN_DIR) / "frames";

json expected() {
    std::ifstream in(kFrames / "expected.json");
    return json::parse(in);
}

void same_poses(const frames::Poses& poses, const json& want) {
    REQUIRE(poses.size() == want.size());
    for (std::size_t i = 0; i < poses.size(); ++i)
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) {
                INFO("pose " << i << " [" << r << "," << c << "]");
                CHECK(std::abs(poses[i](r, c) - want[i][r][c].get<double>()) < 1e-9);
            }
}

}  // namespace

TEST_CASE("sequences open as in Python: names, layout, poses, label paths") {
    const auto all = expected();
    for (const auto& [key, want] : all["sequences"].items()) {
        INFO(key);
        const frames::Sequence sequence(kFrames / want["folder"].get<std::string>());
        CHECK(sequence.names() == want["names"].get<std::vector<std::string>>());
        CHECK(std::string(frames::layout_name(sequence.layout())) == want["layout"].get<std::string>());
        CHECK(fs::relative(sequence.scan_folder(), kFrames).string() == want["scan_folder"].get<std::string>());
        CHECK(sequence.pose_source() == want["pose_source"].get<std::string>());
        if (want["poses"].is_null()) CHECK_FALSE(sequence.poses().has_value());
        else same_poses(*sequence.poses(), want["poses"]);
        for (std::size_t i = 0; i < sequence.size(); ++i)
            CHECK(fs::relative(sequence.label_path(i), kFrames).string() == want["label_paths"][i].get<std::string>());
    }
}

TEST_CASE("pose files read as in Python") {
    const auto all = expected();
    for (const auto& [name, want] : all["pose_files"].items()) {
        INFO(name);
        const fs::path path = kFrames / name;
        const auto file = frames::read_poses(path, path.parent_path() / "calib.txt");
        same_poses(file.poses, want["poses"]);
        if (want["times"].is_null()) CHECK_FALSE(file.times.has_value());
        else CHECK(*file.times == want["times"].get<std::vector<double>>());
    }
}

TEST_CASE("times in file names and natural order as in Python") {
    const auto all = expected();
    for (const auto& [name, want] : all["name_times"].items()) {
        INFO(name);
        const auto found = frames::name_time(name);
        if (want.is_null() || want.is_object()) {  // an object: Python raised; C++ finds no time
            CHECK_FALSE(found.has_value());
        } else {
            REQUIRE(found.has_value());
            CHECK(std::abs(*found - want.get<double>()) <= 1e-12 * std::abs(want.get<double>()));
        }
    }
    auto order = all["natural_order"].get<std::vector<std::string>>();
    std::vector<std::string> shuffled(order.rbegin(), order.rend());
    std::stable_sort(shuffled.begin(), shuffled.end(), [](const auto& a, const auto& b) { return frames::natural_less(a, b); });
    CHECK(shuffled == order);
}

TEST_CASE("raw scans of a sequence are mapped, not copied") {
    const frames::Sequence sequence(kFrames / "odometry" / "08");
    const auto before = memory::Ledger::instance().total();
    std::size_t points = 0;
    for (std::size_t i = 0; i < sequence.size(); ++i) points += sequence.scan(i).size();
    CHECK(points == 4 * 5);
    CHECK(memory::Ledger::instance().total() == before);
    const auto table = sequence.load(0);
    CHECK(table.size() == 5);
    CHECK(table.coordinate(2, 1) == static_cast<double>(sequence.scan(0).points()[2].y));
}
