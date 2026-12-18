// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Class names across taxonomies (KITTI, SemanticKITTI, nuScenes, Argoverse 2) and the rules for boxes read from a
// dataset (datasets.py of the Python version: CONCEPTS, target_name, resolver, untouched, boxed).
#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/labels/class_list.hpp"

namespace mapbarber::labels {

inline constexpr double kGeometryTolerance = 1e-5;

// The class name an export to `taxonomy` ("kitti", "semantickitti", "nuscenes", "argoverse2") writes for `name`.
std::optional<std::string> target_name(std::string_view name, std::string_view taxonomy);

// A dataset's class name -> a class number of `classes`: the same name (any case), else a class of the same kind in
// another taxonomy, else a new class with that name (added to `classes`).
class Resolver {
public:
    explicit Resolver(ClassList& classes) : classes_(classes) {}
    std::uint16_t operator()(std::string_view name);

private:
    ClassList& classes_;
};

std::array<double, 7> geometry(const Box& box);  // centre, size, yaw
// True when a box read from a dataset of format `fmt` still has the class and geometry it was read with.
bool untouched(const Box& box, std::string_view fmt);
// A box read from a dataset: made by hand ("key"), with a "source" record of the dataset's own fields.
Box boxed(Box box, std::string_view fmt, nlohmann::ordered_json fields, std::uint16_t cls);

}  // namespace mapbarber::labels
