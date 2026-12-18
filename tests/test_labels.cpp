// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Class lists and box files against tests/golden/labels, made by the Python version.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/labels/class_list.hpp"

namespace fs = std::filesystem;
using namespace mapbarber::labels;

namespace {
const fs::path kLabels = fs::path(MAPBARBER_GOLDEN_DIR) / "labels";

nlohmann::json expected() {
    std::ifstream in(kLabels / "expected.json");
    return nlohmann::json::parse(in);
}

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

fs::path scratch() {
    auto folder = fs::temp_directory_path() / "mapbarber_labels_test";
    fs::create_directories(folder);
    return folder;
}
}  // namespace

TEST_CASE("class presets, colours and roles as in Python") {
    const auto all = expected();
    for (const auto& [preset, text] : all["presets"].items()) {
        INFO(preset);
        CHECK(ClassList(preset).dumps() == text.get<std::string>());
    }
    for (const auto& [number, rgb] : all["shades"].items()) {
        INFO(number);
        const auto colour = shade(std::stol(number));
        CHECK(std::vector<int>(colour.begin(), colour.end()) == rgb.get<std::vector<int>>());
    }
    for (const auto& [name, role] : all["roles"].items()) {
        INFO(name);
        CHECK(std::string(role_name(guess_role(name))) == role.get<std::string>());
    }
}

TEST_CASE("class files read and write as in Python") {
    const auto all = expected();
    const auto custom = ClassList::load(kLabels / "custom.yaml");
    CHECK(custom.dumps() == all["custom_reread"].get<std::string>());
    CHECK(custom.name(7) == "보행자");
    CHECK(custom.find(5)->wins);
    CHECK(custom.find(300)->soft);
    const auto folder = scratch();
    custom.save(folder / "labels.yaml");
    CHECK(bytes_of(folder / "labels.yaml") == bytes_of(kLabels / "custom.yaml"));
    const auto config = ClassList::load(kLabels / "semantic-kitti.yaml");
    CHECK(config.dumps() == all["config_read"].get<std::string>());
    CHECK(config.rgb(10) == std::array<int, 3>{100, 150, 245});  // color_map is BGR
    CHECK_FALSE(config.contains(99));
    CHECK_THROWS_AS(ClassList().set(0, "zero"), std::invalid_argument);
    fs::remove_all(folder);
}

TEST_CASE("box files read and write as in Python") {
    const auto classes = ClassList("semantickitti");
    const auto folder = scratch();
    auto boxes = load_boxes(kLabels / "boxes_written.json");
    REQUIRE(boxes.size() == 3);
    CHECK(boxes[0].cls == 10);
    CHECK(boxes[0].center[1] == -3.25);
    CHECK(boxes[2].extra["source"]["fields"][0] == "Car");

    save_boxes(folder / "with_frame.json", boxes, classes, "000003");
    CHECK(bytes_of(folder / "with_frame.json") == bytes_of(kLabels / "boxes_written.json"));
    save_boxes(folder / "round_trip.json", boxes, classes);
    CHECK(bytes_of(folder / "round_trip.json") == bytes_of(kLabels / "boxes_round_trip.json"));

    boxes[1].center = {1.5, 2.0, 3.0};  // an edited box is written with its new values
    save_boxes(folder / "moved.json", boxes, classes);
    CHECK(bytes_of(folder / "moved.json") == bytes_of(kLabels / "boxes_moved.json"));
    fs::remove_all(folder);
}

TEST_CASE("floats are spelled as Python spells them") {
    using nlohmann::ordered_json;
    CHECK(python_json(ordered_json(2.0)) == "2.0");
    CHECK(python_json(ordered_json(0.1)) == "0.1");
    CHECK(python_json(ordered_json(1e-05)) == "1e-05");
    CHECK(python_json(ordered_json(0.0001)) == "0.0001");
    CHECK(python_json(ordered_json(1e16)) == "1e+16");
    CHECK(python_json(ordered_json(123456789012345.0)) == "123456789012345.0");
    CHECK(python_json(ordered_json(-0.0)) == "-0.0");
    CHECK(python_json(ordered_json(1.5e300)) == "1.5e+300");
}
