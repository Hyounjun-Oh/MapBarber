// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// 3D boxes of a cloud or frame (boxes.save / boxes.load of the Python version): `name.boxes.json` or
// `boxes/<frame>.json`, in the sensor frame. Field order and number formatting follow Python's json.dump, so a
// file read and written back by either version is the same file.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include "mapbarber/labels/class_list.hpp"

namespace mapbarber::labels {

struct Box {
    std::uint16_t cls = 0;
    std::uint32_t instance = 0;
    std::array<double, 3> center{}, size{};  // geometric centre; length, width, height
    double yaw = 0;
    // Optional fields keep their JSON values as read (points, score, left, key, accepted, source).
    nlohmann::ordered_json extra = nlohmann::ordered_json::object();
    // What the file said, so a box that was not changed is written back exactly (an int stays an int).
    struct Read {
        bool has_instance = true;
        nlohmann::ordered_json center, size, yaw;
    } read;
};

// Rows lacking center, size or yaw are skipped; unknown fields are dropped (as in Python).
std::vector<Box> load_boxes(const std::filesystem::path& path);
void save_boxes(const std::filesystem::path& path, const std::vector<Box>& boxes, const ClassList& classes,
                const std::optional<std::string>& frame = std::nullopt);

// Python's json.dump(..., indent=indent, ensure_ascii=ensure_ascii); indent < 0 writes on one line (", " and ": ").
std::string python_json(const nlohmann::ordered_json& value, int indent = 1, bool ensure_ascii = false);

}  // namespace mapbarber::labels
