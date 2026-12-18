// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/frames/poses.hpp"

#include <Eigen/Dense>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <numeric>
#include <regex>
#include <stdexcept>

#include "mapbarber/io/text.hpp"

namespace mapbarber::frames {

namespace fs = std::filesystem;

Eigen::Matrix3d rotation_from_quaternion(double qx, double qy, double qz, double qw) {
    const double norm = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    qx /= norm, qy /= norm, qz /= norm, qw /= norm;
    Eigen::Matrix3d r;
    r << 1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw),
        2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw),
        2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy);
    return r;
}

Eigen::Matrix3d rotation_from_rpy(double roll, double pitch, double yaw) {
    const double cr = std::cos(roll), sr = std::sin(roll), cp = std::cos(pitch), sp = std::sin(pitch);
    const double cy = std::cos(yaw), sy = std::sin(yaw);
    Eigen::Matrix3d r;
    r << cy * cp, cy * sp * sr - sy * cr, cy * sp * cr + sy * sr,
        sy * cp, sy * sp * sr + cy * cr, sy * sp * cr - cy * sr,
        -sp, cp * sr, cp * cr;
    return r;
}

namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// frames._NAMES, in order: the first name of each quantity that the header holds wins.
const std::vector<std::pair<std::string, std::vector<std::string>>> kNames = {
    {"time", {"timestamp", "time", "t", "stamp", "sec", "secs", "seconds"}}, {"x", {"x", "tx", "px", "pos_x"}},
    {"y", {"y", "ty", "py", "pos_y"}}, {"z", {"z", "tz", "pz", "pos_z"}}, {"qx", {"qx", "q_x", "rx"}},
    {"qy", {"qy", "q_y", "ry"}}, {"qz", {"qz", "q_z", "rz"}}, {"qw", {"qw", "q_w", "w"}}, {"roll", {"roll"}},
    {"pitch", {"pitch"}}, {"yaw", {"yaw", "heading"}}};

std::optional<std::map<std::string, std::size_t>> columns_named(const std::vector<std::string>& words) {
    std::vector<std::string> lowered;
    for (const auto& word : words) {
        std::string w = word;
        w.erase(0, w.find_first_not_of(" \t"));
        w.erase(w.find_last_not_of(" \t") + 1);
        lowered.push_back(lower(w));
    }
    std::map<std::string, std::size_t> found;
    for (const auto& [key, names] : kNames)
        for (const auto& name : names) {
            const auto at = std::find(lowered.begin(), lowered.end(), name);
            if (at != lowered.end()) {
                found[key] = static_cast<std::size_t>(at - lowered.begin());
                break;
            }
        }
    auto has = [&](std::initializer_list<const char*> keys) {
        return std::all_of(keys.begin(), keys.end(), [&](const char* k) { return found.count(k) > 0; });
    };
    if (has({"x", "y", "z"}) && (has({"qx", "qy", "qz", "qw"}) || has({"roll", "pitch", "yaw"}))) return found;
    return std::nullopt;
}

Eigen::Vector4d quaternion_of(const Eigen::Matrix3d& m) {  // frames._quaternion: (w, x, y, z)
    const double w = std::sqrt(std::max(0.0, 1.0 + m(0, 0) + m(1, 1) + m(2, 2))) / 2;
    const double x = std::copysign(std::sqrt(std::max(0.0, 1.0 + m(0, 0) - m(1, 1) - m(2, 2))) / 2, m(2, 1) - m(1, 2));
    const double y = std::copysign(std::sqrt(std::max(0.0, 1.0 - m(0, 0) + m(1, 1) - m(2, 2))) / 2, m(0, 2) - m(2, 0));
    const double z = std::copysign(std::sqrt(std::max(0.0, 1.0 - m(0, 0) - m(1, 1) + m(2, 2))) / 2, m(1, 0) - m(0, 1));
    const Eigen::Vector4d q(w, x, y, z);
    return q / q.norm();
}

}  // namespace

std::optional<Pose> read_rigid(const fs::path& path) {
    std::ifstream in(path);
    if (path.empty() || !in) return std::nullopt;
    std::map<std::string, std::vector<double>> values;
    for (std::string line; std::getline(in, line);) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        key.erase(0, key.find_first_not_of(" \t"));
        key.erase(key.find_last_not_of(" \t") + 1);
        if (key != "R" && key != "T") continue;
        std::vector<double> numbers;
        for (const auto word : io::text::split(std::string_view(line).substr(colon + 1)))
            if (const auto v = io::text::to_double(word)) numbers.push_back(*v);
        values[key] = numbers;
    }
    if (values["R"].size() != 9 || values["T"].size() != 3) return std::nullopt;
    Pose out = Pose::Identity();
    for (int i = 0; i < 9; ++i) out(i / 3, i % 3) = values["R"][static_cast<std::size_t>(i)];
    for (int i = 0; i < 3; ++i) out(i, 3) = values["T"][static_cast<std::size_t>(i)];
    return out;
}

std::optional<Pose> lidar_to_camera(const fs::path& path) {
    std::ifstream in(path);
    if (path.empty() || !in) return std::nullopt;
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("Tr:", 0) != 0 && line.rfind("Tr ", 0) != 0) continue;
        std::vector<double> numbers;
        for (const auto word : io::text::split(std::string_view(line).substr(line.find_first_of(": ") + 1)))
            if (const auto v = io::text::to_double(word)) numbers.push_back(*v);
        if (numbers.size() < 12) return std::nullopt;
        Pose out = Pose::Identity();
        for (int i = 0; i < 12; ++i) out(i / 4, i % 4) = numbers[static_cast<std::size_t>(i)];
        return out;
    }
    return std::nullopt;
}

PoseFile read_poses(const fs::path& path, const fs::path& calibration) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    static const std::regex starts_with_number(R"(^[-+.\d])");
    std::optional<std::map<std::string, std::size_t>> header;
    std::vector<std::vector<double>> rows;
    for (std::string line; std::getline(in, line);) {
        std::string spaced = line;
        std::replace(spaced.begin(), spaced.end(), ',', ' ');
        std::replace(spaced.begin(), spaced.end(), ';', ' ');
        const auto words = io::text::split(spaced);
        if (words.empty()) continue;
        const auto first = line.find_first_not_of(" \t\r\n\v\f");
        if ((first != std::string::npos && line[first] == '#') || !std::regex_search(std::string(words[0]), starts_with_number)) {
            std::vector<std::string> names;
            for (const auto word : words)
                if (word != "#") names.emplace_back(std::string(word).erase(0, std::string(word).find_first_not_of('#')));
            if (!header) header = columns_named(names);
            continue;
        }
        std::vector<double> row;
        for (const auto word : words) {
            const auto value = io::text::to_double(word);
            if (!value) throw std::runtime_error(path.string() + ": could not read '" + std::string(word) + "' as a number");
            row.push_back(*value);
        }
        if (!rows.empty() && row.size() != rows.front().size())
            throw std::runtime_error(path.string() + ": pose rows of different lengths");
        rows.push_back(std::move(row));
    }
    if (rows.empty()) throw std::runtime_error("the pose file holds no numbers");
    PoseFile out;
    out.poses.assign(rows.size(), Pose::Identity());
    const std::size_t width = rows.front().size();
    if (header) {
        const auto& h = *header;
        if (h.count("time")) out.times.emplace();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            out.poses[i].block<3, 1>(0, 3) << row.at(h.at("x")), row.at(h.at("y")), row.at(h.at("z"));
            out.poses[i].block<3, 3>(0, 0) = h.count("qx")
                ? rotation_from_quaternion(row.at(h.at("qx")), row.at(h.at("qy")), row.at(h.at("qz")), row.at(h.at("qw")))
                : rotation_from_rpy(row.at(h.at("roll")), row.at(h.at("pitch")), row.at(h.at("yaw")));
            if (out.times) out.times->push_back(row.at(h.at("time")));
        }
    } else if (width == 12 || width == 16) {
        const auto link = width == 12 ? lidar_to_camera(calibration) : std::nullopt;
        const Pose back = link ? Pose(link->inverse()) : Pose::Identity();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            for (int k = 0; k < 12; ++k) out.poses[i](k / 4, k % 4) = rows[i][static_cast<std::size_t>(k)];
            if (link) out.poses[i] = back * out.poses[i] * *link;
        }
    } else if (width == 7 || width == 8) {
        if (width == 8) out.times.emplace();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const double* v = rows[i].data() + (width - 7);
            out.poses[i].block<3, 1>(0, 3) << v[0], v[1], v[2];
            out.poses[i].block<3, 3>(0, 0) = rotation_from_quaternion(v[3], v[4], v[5], v[6]);
            if (out.times) out.times->push_back(rows[i][0]);
        }
    } else {
        throw std::runtime_error("pose rows must hold 12 or 16 numbers (a matrix), [time] x y z qx qy qz qw, "
                                 "or columns named in a header line");
    }
    return out;
}

Poses interpolate(const Poses& poses_in, const std::vector<double>& times_in, const std::vector<double>& wanted) {
    std::vector<std::size_t> order(times_in.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return times_in[a] < times_in[b]; });
    Poses poses;
    std::vector<double> times;
    for (const auto i : order) poses.push_back(poses_in[i]), times.push_back(times_in[i]);
    Poses out(wanted.size(), Pose::Identity());
    for (std::size_t index = 0; index < wanted.size(); ++index) {
        const double moment = wanted[index];
        std::size_t right = 0;
        if (times.size() > 1) {
            const auto at = static_cast<std::size_t>(std::lower_bound(times.begin(), times.end(), moment) - times.begin());
            right = std::clamp<std::size_t>(at, 1, times.size() - 1);
        }
        const std::size_t left = right > 0 ? right - 1 : 0;
        const double span = times[right] - times[left];
        const double share = span <= 0 ? 0.0 : std::clamp((moment - times[left]) / span, 0.0, 1.0);
        out[index].block<3, 1>(0, 3) = poses[left].block<3, 1>(0, 3) * (1 - share) + poses[right].block<3, 1>(0, 3) * share;
        const Eigen::Vector4d a = quaternion_of(poses[left].block<3, 3>(0, 0));
        Eigen::Vector4d b = quaternion_of(poses[right].block<3, 3>(0, 0));
        if (a.dot(b) < 0) b = -b;
        const double angle = std::acos(std::clamp(a.dot(b), -1.0, 1.0));
        const Eigen::Vector4d q = angle < 1e-9 ? a : Eigen::Vector4d((std::sin((1 - share) * angle) * a + std::sin(share * angle) * b) / std::sin(angle));
        out[index].block<3, 3>(0, 0) = rotation_from_quaternion(q[1], q[2], q[3], q[0]);
    }
    return out;
}

Poses gnss_poses(const std::vector<std::vector<double>>& rows) {
    constexpr double kEarthRadius = 6378137.0;
    constexpr double kDegree = 3.14159265358979323846 / 180.0;
    Poses poses(rows.size(), Pose::Identity());
    if (rows.empty()) return poses;
    const double scale = std::cos(rows[0][0] * kDegree);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        const double east = scale * kEarthRadius * (r[1] * kDegree);
        const double north = scale * kEarthRadius * std::log(std::tan((90.0 + r[0]) * kDegree / 2.0));
        poses[i].block<3, 1>(0, 3) << east, north, r[2];
        poses[i].block<3, 3>(0, 0) = rotation_from_rpy(r[3], r[4], r[5]);
    }
    const Pose back = poses[0].inverse();
    for (auto& pose : poses) pose = back * pose;
    return poses;
}

std::optional<double> name_time(std::string_view name) {
    static const std::regex number(R"(\d+(?:\.\d+)?)");
    std::vector<std::string> found;
    const std::string text(name);
    for (auto it = std::sregex_iterator(text.begin(), text.end(), number); it != std::sregex_iterator(); ++it)
        found.push_back(it->str());
    if (found.empty()) return std::nullopt;
    const std::string& last = found.back();
    const std::string value_text = (last.find('.') != std::string::npos || found.size() == 1) ? last : found[found.size() - 2] + "." + last;
    const auto parsed = io::text::to_double(value_text);
    if (!parsed) return std::nullopt;  // Python raises here ("1.5e3" -> "1.5.3"); no time is the safe answer
    double value = *parsed;
    for (const auto& [limit, factor] : {std::pair{1e17, 1e-9}, std::pair{1e14, 1e-6}, std::pair{1e11, 1e-3}})
        if (value > limit) return value * factor;
    return value;
}

bool natural_less(std::string_view a, std::string_view b) {
    // re.split(r"(\d+)") pieces: text (lower-cased) and numbers, alternating, compared in turn.
    auto pieces = [](std::string_view s) {
        std::vector<std::pair<bool, std::string>> out;  // (is number, text)
        std::size_t at = 0;
        std::string text;
        while (at < s.size()) {
            if (std::isdigit(static_cast<unsigned char>(s[at]))) {
                out.emplace_back(false, lower(text));
                text.clear();
                const std::size_t start = at;
                while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) ++at;
                out.emplace_back(true, std::string(s.substr(start, at - start)));
            } else {
                text += s[at++];
            }
        }
        out.emplace_back(false, lower(text));
        return out;
    };
    const auto pa = pieces(a), pb = pieces(b);
    for (std::size_t i = 0; i < pa.size() && i < pb.size(); ++i) {
        if (pa[i].first) {  // numbers: by value (leading zeros do not count)
            const auto strip = [](const std::string& s) { const auto nz = s.find_first_not_of('0'); return nz == std::string::npos ? std::string("0") : s.substr(nz); };
            const std::string x = strip(pa[i].second), y = strip(pb[i].second);
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
        } else if (pa[i].second != pb[i].second) {
            return pa[i].second < pb[i].second;
        }
    }
    return pa.size() < pb.size();
}

}  // namespace mapbarber::frames
