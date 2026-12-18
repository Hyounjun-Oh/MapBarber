// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Opening a folder of frames or one sequence of a benchmark dataset (`folder::part`) — datasets.py of the Python
// version. Readers: nuScenes, Argoverse 2 and KITTI object / tracking / raw tracklets, tried in this order.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mapbarber/frames/sequence.hpp"

namespace mapbarber::datasets {

std::pair<std::string, std::optional<std::string>> split(const std::string& path);
std::string join(const std::string& folder, const std::optional<std::string>& part);

// The sequences a dataset folder holds, when it holds more than one and the path does not choose one yet.
std::vector<std::string> parts(const std::string& path);
// Throws std::runtime_error for a folder without frames or a part the dataset does not have.
std::unique_ptr<frames::Sequence> open_sequence(const std::string& path);

}  // namespace mapbarber::datasets
