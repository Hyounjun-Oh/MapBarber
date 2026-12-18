// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/labels/class_list.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <utility>

#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"

namespace mapbarber::labels {

namespace {

struct Preset {
    int number;
    const char* name;
    std::optional<Role> role;  // unset: guessed from the name
};

const std::vector<Preset> kLas = {{1, "unassigned", {}}, {2, "ground", {}}, {3, "low vegetation", {}}, {4, "medium vegetation", {}},
    {5, "high vegetation", {}}, {6, "building", {}}, {7, "low noise", {}}, {9, "water", {}}, {10, "rail", {}},
    {11, "road surface", {}}, {13, "wire guard", {}}, {14, "wire conductor", {}}, {15, "transmission tower", {}},
    {16, "wire connector", {}}, {17, "bridge deck", {}}, {18, "high noise", {}}};
const std::vector<Preset> kKitti = {{1, "outlier", {}}, {10, "car", {}}, {11, "bicycle", {}}, {13, "bus", {}}, {15, "motorcycle", {}},
    {16, "on-rails", {}}, {18, "truck", {}}, {20, "other-vehicle", {}}, {30, "person", {}}, {31, "bicyclist", {}},
    {32, "motorcyclist", {}}, {40, "road", {}}, {44, "parking", {}}, {48, "sidewalk", {}}, {49, "other-ground", {}},
    {50, "building", {}}, {51, "fence", {}}, {52, "other-structure", {}}, {60, "lane-marking", {}}, {70, "vegetation", {}},
    {71, "trunk", {}}, {72, "terrain", {}}, {80, "pole", {}}, {81, "traffic-sign", {}}, {99, "other-object", {}},
    {252, "moving-car", {}}, {253, "moving-bicyclist", {}}, {254, "moving-person", {}}, {255, "moving-motorcyclist", {}},
    {256, "moving-on-rails", {}}, {257, "moving-bus", {}}, {258, "moving-truck", {}}, {259, "moving-other-vehicle", {}}};
const std::vector<Preset> kIndoor = {{1, "floor", Role::Free}, {2, "wall", Role::Obstacle}, {3, "ceiling", Role::Ignore},
    {4, "door", Role::Obstacle}, {5, "furniture", Role::Obstacle}, {6, "machine", Role::Obstacle}, {7, "person", Role::Ignore},
    {8, "moving object", Role::Ignore}, {9, "noise", Role::Ignore}};

const std::vector<std::pair<Role, std::vector<std::string_view>>> kRoleHints = {
    {Role::Free, {"ground", "road", "floor", "parking", "sidewalk", "terrain", "lane"}},
    {Role::Ignore, {"noise", "outlier", "moving", "person", "cyclist", "unassigned"}}};
const std::vector<std::string_view> kSoftHints = {"person", "people", "pedestrian", "cyclist", "rider", "animal", "human"};

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::array<double, 3> hsv_to_rgb(double h, double s, double v) {  // colorsys.hsv_to_rgb
    if (s == 0.0) return {v, v, v};
    int i = static_cast<int>(h * 6.0);
    const double f = h * 6.0 - i;
    const double p = v * (1.0 - s), q = v * (1.0 - s * f), t = v * (1.0 - s * (1.0 - f));
    switch (i % 6) {
        case 0: return {v, t, p};
        case 1: return {q, v, p};
        case 2: return {p, v, t};
        case 3: return {p, q, v};
        case 4: return {t, p, v};
        default: return {v, p, q};
    }
}

long python_mod(long a, long b) { return ((a % b) + b) % b; }

}  // namespace

std::string_view role_name(Role role) noexcept {
    switch (role) {
        case Role::Obstacle: return "obstacle";
        case Role::Free: return "free";
        case Role::Ignore: return "ignore";
    }
    return "obstacle";
}

std::optional<Role> role_from(std::string_view name) noexcept {
    if (name == "obstacle") return Role::Obstacle;
    if (name == "free") return Role::Free;
    if (name == "ignore") return Role::Ignore;
    return std::nullopt;
}

std::array<int, 3> shade(long number) {
    const double hue = std::fmod(static_cast<double>(number) * 0.6180339887, 1.0);
    const double saturation = 0.55 + 0.4 * static_cast<double>(python_mod(number * 7, 3)) / 2;
    const double value = 0.95 - 0.25 * static_cast<double>(python_mod(number * 5, 3)) / 2;
    const auto rgb = hsv_to_rgb(hue < 0 ? hue + 1.0 : hue, saturation, value);
    return {static_cast<int>(rgb[0] * 255), static_cast<int>(rgb[1] * 255), static_cast<int>(rgb[2] * 255)};
}

Role guess_role(std::string_view name) {
    const std::string lowered = lower(name);
    for (const auto& [role, hints] : kRoleHints)
        for (const auto hint : hints)
            if (lowered.find(hint) != std::string::npos) return role;
    return Role::Obstacle;
}

ClassList::ClassList(std::string_view preset) {
    const std::vector<Preset>* source = preset == "indoor" ? &kIndoor : preset == "semantickitti" ? &kKitti : preset == "las" ? &kLas : nullptr;
    if (!source) return;
    for (const auto& entry : *source) set(entry.number, entry.name, std::nullopt, entry.role.value_or(guess_role(entry.name)));
}

void ClassList::set(long number, std::string name, std::optional<std::vector<int>> rgb, Role role, bool wins, std::optional<bool> soft) {
    if (number <= 0 || number >= 65536) throw std::invalid_argument("class numbers run from 1 to 65535");
    ClassInfo info;
    if (rgb) {
        info.rgb = *rgb;
    } else {
        const auto colour = shade(number);
        info.rgb.assign(colour.begin(), colour.end());
    }
    const std::string lowered = lower(name);
    info.soft = soft.value_or(std::any_of(kSoftHints.begin(), kSoftHints.end(), [&](std::string_view h) { return lowered.find(h) != std::string::npos; }));
    info.name = std::move(name);
    info.role = role;
    info.wins = wins;
    items_[static_cast<std::uint16_t>(number)] = std::move(info);
}

std::vector<std::uint16_t> ClassList::numbers() const {
    std::vector<std::uint16_t> out;
    for (const auto& [number, _] : items_) out.push_back(number);
    return out;
}

const ClassInfo* ClassList::find(long number) const {
    if (!contains(number)) return nullptr;
    return &items_.at(static_cast<std::uint16_t>(number));
}

std::string ClassList::name(long number) const {
    if (const auto* info = find(number)) return info->name;
    return number == kUnlabeled ? std::string() : std::to_string(number);
}

std::array<int, 3> ClassList::rgb(long number) const {
    if (const auto* info = find(number); info && info->rgb.size() == 3) return {info->rgb[0], info->rgb[1], info->rgb[2]};
    return number == kUnlabeled ? kUnlabeledRgb : shade(number);
}

std::vector<std::uint16_t> ClassList::priority() const {
    auto out = numbers();
    std::stable_sort(out.begin(), out.end(), [this](auto a, auto b) { return static_cast<int>(find(a)->role) < static_cast<int>(find(b)->role); });
    return out;
}
std::vector<std::uint16_t> ClassList::dominant() const {
    auto out = numbers();
    std::erase_if(out, [this](auto number) { return !find(number)->wins; });
    return out;
}

std::uint16_t ClassList::next_free() const {
    std::uint16_t number = 1;
    while (items_.count(number)) ++number;
    return number;
}

std::string ClassList::dumps() const {
    std::string out = "# MapBarber label classes\nclasses:\n";
    for (const auto& [number, item] : items_) {
        std::string name;
        for (const char c : item.name) {
            if (c == '\\') name += "\\\\";
            else if (c == '"') name += "\\\"";
            else name += c;
        }
        std::string colour;
        for (std::size_t i = 0; i < item.rgb.size(); ++i) colour += (i ? ", " : "") + std::to_string(item.rgb[i]);
        out += "  - {id: " + std::to_string(number) + ", name: \"" + name + "\", color: [" + colour + "], role: " +
               std::string(role_name(item.role)) + (item.wins ? ", wins: true" : "") + ", soft: " + (item.soft ? "true" : "false") + "}\n";
    }
    return out;
}

ClassList ClassList::loads(std::string_view text) {
    static const std::regex entry(
        R"re(id:\s*(\d+).*?name:\s*"((?:[^"\\]|\\.)*)"(?:.*?color:\s*\[([^\]]*)\])?(?:.*?role:\s*(\w+))?(?:.*?wins:\s*(\w+))?(?:.*?soft:\s*(\w+))?)re");
    static const std::regex head(R"(^(\w+):\s*(#.*)?$)");
    static const std::regex pair(R"(^\s+(\d+)\s*:\s*(.+?)\s*$)");
    ClassList out;
    std::string section;
    std::map<long, std::vector<int>> colours;
    for (const auto raw : io::text::lines(text)) {
        const std::string line(raw);
        std::smatch found;
        if (std::regex_search(line, found, entry)) {
            std::optional<std::vector<int>> rgb;
            if (found[3].matched && found[3].length() > 0) {
                std::vector<int> values;
                std::string colour = found[3].str();
                std::replace(colour.begin(), colour.end(), ',', ' ');
                for (const auto word : io::text::split(colour)) values.push_back(static_cast<int>(*io::text::to_double(word)));
                rgb = values;
            }
            std::string name = found[2].str();
            for (std::size_t at = 0; (at = name.find("\\\"", at)) != std::string::npos;) name.replace(at, 2, "\""), ++at;
            for (std::size_t at = 0; (at = name.find("\\\\", at)) != std::string::npos;) name.replace(at, 2, "\\"), ++at;
            const auto role = found[4].matched ? role_from(found[4].str()) : std::optional<Role>();
            std::optional<bool> soft;
            if (found[6].matched) soft = found[6].str() == "true";
            out.set(std::stol(found[1].str()), name, rgb, role.value_or(Role::Obstacle), found[5].matched && found[5].str() == "true", soft);
            continue;
        }
        if (std::regex_match(line, found, head)) {
            section = found[1].str();
            continue;
        }
        const std::string before_comment = line.substr(0, line.find(" #"));
        if (!std::regex_match(before_comment, found, pair)) continue;
        const long number = std::stol(found[1].str());
        std::string value = found[2].str();
        if (section == "labels" && number != kUnlabeled) {
            const auto first = value.find_first_not_of("\"'");
            const auto last = value.find_last_not_of("\"'");
            const std::string name = first == std::string::npos ? std::string() : value.substr(first, last - first + 1);
            out.set(number, name, std::nullopt, guess_role(name));
        } else if (section == "color_map") {
            const auto first = value.find_first_not_of("[]");
            const auto last = value.find_last_not_of("[]");
            std::string inner = first == std::string::npos ? std::string() : value.substr(first, last - first + 1);
            std::replace(inner.begin(), inner.end(), ',', ' ');
            std::vector<int> bgr;
            for (const auto word : io::text::split(inner)) bgr.push_back(static_cast<int>(*io::text::to_double(word)));
            colours[number] = std::vector<int>(bgr.rbegin(), bgr.rend());
        }
    }
    for (const auto& [number, rgb] : colours)
        if (out.contains(number) && rgb.size() == 3) out.items_[static_cast<std::uint16_t>(number)].rgb = rgb;
    return out;
}

void ClassList::save(const std::filesystem::path& path) const {
    io::write_replacing(path, [&](std::ostream& out) { out << dumps(); });
}

ClassList ClassList::load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return loads(text);
}

}  // namespace mapbarber::labels
