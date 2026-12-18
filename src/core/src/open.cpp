// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/datasets/open.hpp"

#include <algorithm>
#include <stdexcept>

#include "mapbarber/datasets/argoverse.hpp"
#include "mapbarber/datasets/kitti.hpp"
#include "mapbarber/datasets/nuscenes.hpp"

namespace mapbarber::datasets {

namespace fs = std::filesystem;

std::pair<std::string, std::optional<std::string>> split(const std::string& path) {
    const auto at = path.find("::");
    if (at == std::string::npos) return {path, std::nullopt};
    const std::string part = path.substr(at + 2);
    return {path.substr(0, at), part.empty() ? std::nullopt : std::optional<std::string>(part)};
}

std::string join(const std::string& folder, const std::optional<std::string>& part) { return part ? folder + "::" + *part : folder; }

namespace {
enum class Reader { NuScenes, Argoverse2, Kitti };
struct Located {
    Reader reader;
    fs::path root;
    std::vector<std::string> parts;
    std::optional<std::string> chosen;
};

// The readers in Python's order: nuScenes, Argoverse 2, KITTI.
std::optional<Located> find(const std::string& folder) {
    std::error_code ec;
    const fs::path absolute = fs::absolute(folder).lexically_normal();
    const fs::path clean = absolute.filename().empty() ? absolute.parent_path() : absolute;
    if (!fs::is_directory(clean, ec)) return std::nullopt;
    if (auto found = nuscenes::find(clean)) return Located{Reader::NuScenes, found->root, found->parts, std::nullopt};
    if (auto found = argoverse::find(clean)) return Located{Reader::Argoverse2, found->root, found->parts, found->chosen};
    if (auto found = kitti::find(clean)) return Located{Reader::Kitti, found->root, found->parts, found->chosen};
    return std::nullopt;
}
}  // namespace

std::vector<std::string> parts(const std::string& path) {
    const auto [folder, part] = split(path);
    const auto found = find(folder);
    if (!found || part || found->chosen) return {};
    return found->parts.size() > 1 ? found->parts : std::vector<std::string>{};
}

std::unique_ptr<frames::Sequence> open_sequence(const std::string& path) {
    const auto [folder, part] = split(path);
    const auto found = find(folder);
    if (!found) return std::make_unique<frames::Sequence>(folder);
    std::optional<std::string> chosen = part ? part : found->chosen;
    if (!chosen && !found->parts.empty()) chosen = found->parts.front();
    if (!found->parts.empty() && std::find(found->parts.begin(), found->parts.end(), *chosen) == found->parts.end())
        throw std::runtime_error(*chosen + " is not one of the sequences in " + found->root.string());
    if (found->reader == Reader::NuScenes) return nuscenes::load(found->root, *chosen);
    if (found->reader == Reader::Argoverse2) return argoverse::load(found->root, *chosen);
    return kitti::load(found->root, found->parts.empty() ? std::nullopt : chosen);
}

}  // namespace mapbarber::datasets
