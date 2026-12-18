// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Label classes by number (labels.ClassList of the Python version): presets, colours, roles, and the
// labels.yaml text both versions read and write. Class 0 always exists and means "not labeled".
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::labels {

inline constexpr std::uint16_t kUnlabeled = 0;
inline constexpr std::array<int, 3> kUnlabeledRgb = {150, 150, 150};

enum class Role { Obstacle, Free, Ignore };
std::string_view role_name(Role role) noexcept;  // "obstacle", "free", "ignore"
std::optional<Role> role_from(std::string_view name) noexcept;

std::array<int, 3> shade(long number);  // a distinct, repeatable colour for a class or object number
Role guess_role(std::string_view name);

struct ClassInfo {
    std::string name;
    std::vector<int> rgb;
    Role role = Role::Obstacle;
    bool wins = false;
    bool soft = false;  // changes shape while it moves (people)
};

class ClassList {
public:
    // "indoor", "semantickitti", "las" or "blank".
    explicit ClassList(std::string_view preset = "blank");

    // Throws std::invalid_argument unless 0 < number < 65536. `soft` unset: decided from the name.
    void set(long number, std::string name, std::optional<std::vector<int>> rgb = std::nullopt, Role role = Role::Obstacle,
             bool wins = false, std::optional<bool> soft = std::nullopt);
    void remove(long number) { items_.erase(static_cast<std::uint16_t>(number)); }

    std::vector<std::uint16_t> numbers() const;
    std::size_t size() const noexcept { return items_.size(); }
    bool contains(long number) const { return number > 0 && number < 65536 && items_.count(static_cast<std::uint16_t>(number)); }
    const ClassInfo* find(long number) const;
    std::string name(long number) const;
    std::array<int, 3> rgb(long number) const;
    std::uint16_t next_free() const;
    // For voting: the order that settles ties (obstacles, then free surface, then ignored classes, then by number), and
    // the classes that win a voxel with a single point.
    std::vector<std::uint16_t> priority() const;
    std::vector<std::uint16_t> dominant() const;

    std::string dumps() const;
    // A file written by dumps(), or the labels: / color_map: sections of a SemanticKITTI config.
    static ClassList loads(std::string_view text);
    void save(const std::filesystem::path& path) const;
    static ClassList load(const std::filesystem::path& path);

private:
    std::map<std::uint16_t, ClassInfo> items_;
};

}  // namespace mapbarber::labels
