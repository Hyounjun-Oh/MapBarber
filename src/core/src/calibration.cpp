// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/frames/calibration.hpp"

#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "mapbarber/frames/poses.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"

namespace mapbarber::frames {

namespace fs = std::filesystem;

namespace {
Matrix34 flat() {
    Matrix34 m = Matrix34::Zero();
    m.block<3, 3>(0, 0).setIdentity();
    return m;
}
Matrix34 rows34(const std::vector<double>& v) {
    Matrix34 m;
    for (int i = 0; i < 12; ++i) m(i / 4, i % 4) = v[static_cast<std::size_t>(i)];
    return m;
}
// 'key: numbers' lines of a calibration file (frames._numbers): the values of lines whose numbers all parse.
std::map<std::string, std::vector<double>> numbers(const fs::path& path) {
    std::map<std::string, std::vector<double>> found;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        key.erase(0, key.find_first_not_of(" \t"));
        key.erase(key.find_last_not_of(" \t\r") + 1);
        std::vector<double> values;
        bool ok = true;
        for (const auto word : io::text::split(std::string_view(line).substr(colon + 1))) {
            const auto v = io::text::to_double(word);
            if (!v) { ok = false; break; }
            values.push_back(*v);
        }
        if (ok && !values.empty()) found[key] = values;
    }
    return found;
}
}  // namespace

KittiCalibration default_calibration() {
    KittiCalibration calib;
    for (auto& p : calib.P) p = flat();
    calib.R0_rect.setIdentity();
    calib.velo_to_cam << 0, -1, 0, 0, 0, 0, -1, 0, 1, 0, 0, 0;
    return calib;
}

KittiCalibration recording_calibration(const fs::path& folder) {
    KittiCalibration calib = default_calibration();
    if (folder.empty()) return calib;
    for (const fs::path& base : {folder, folder.parent_path()}) {
        if (const auto velo = read_rigid(base / "calib_velo_to_cam.txt")) {
            calib.velo_to_cam = velo->block<3, 4>(0, 0);
            const auto cameras = numbers(base / "calib_cam_to_cam.txt");
            for (int i = 0; i < 4; ++i)
                if (const auto it = cameras.find("P_rect_0" + std::to_string(i)); it != cameras.end() && it->second.size() == 12)
                    calib.P[static_cast<std::size_t>(i)] = rows34(it->second);
            if (const auto it = cameras.find("R_rect_00"); it != cameras.end() && it->second.size() == 9)
                for (int i = 0; i < 9; ++i) calib.R0_rect(i / 3, i % 3) = it->second[static_cast<std::size_t>(i)];
            if (const auto it = cameras.find("S_rect_02"); it != cameras.end() && it->second.size() >= 2)
                calib.s_rect_02 = std::array<double, 2>{it->second[0], it->second[1]};
            if (const auto imu = read_rigid(base / "calib_imu_to_velo.txt")) calib.imu_to_velo = imu->block<3, 4>(0, 0);
            return calib;
        }
        const auto odometry = numbers(base / "calib.txt");
        if (const auto tr = odometry.find("Tr"); tr != odometry.end() && tr->second.size() == 12) {
            for (int i = 0; i < 4; ++i)
                if (const auto it = odometry.find("P" + std::to_string(i)); it != odometry.end() && it->second.size() == 12)
                    calib.P[static_cast<std::size_t>(i)] = rows34(it->second);
            calib.velo_to_cam = rows34(tr->second);
            return calib;
        }
    }
    return calib;
}

KittiCalibration read_calibration_file(const fs::path& path) {
    KittiCalibration calib = default_calibration();
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    static const std::map<std::string, std::string> aliases = {{"R_rect", "R0_rect"}, {"Tr_velo_cam", "Tr_velo_to_cam"}, {"Tr_imu_velo", "Tr_imu_to_velo"}};
    for (std::string line; std::getline(in, line);) {
        std::string head, rest;
        if (const auto colon = line.find(':'); colon != std::string::npos) {
            head = line.substr(0, colon), rest = line.substr(colon + 1);
        } else {
            std::string stripped = line;
            stripped.erase(0, stripped.find_first_not_of(" \t\r\n"));
            stripped.erase(stripped.find_last_not_of(" \t\r\n") + 1);
            const auto space = stripped.find(' ');
            head = stripped.substr(0, space);
            rest = space == std::string::npos ? std::string() : stripped.substr(space + 1);
        }
        head.erase(0, head.find_first_not_of(" \t"));
        head.erase(head.find_last_not_of(" \t\r") + 1);
        const std::string key = aliases.count(head) ? aliases.at(head) : head;
        std::vector<double> values;
        bool ok = true;
        for (const auto word : io::text::split(rest)) {
            const auto v = io::text::to_double(word);
            if (!v) { ok = false; break; }
            values.push_back(*v);
        }
        if (!ok) continue;
        if (key == "R0_rect" && values.size() == 9) {
            for (int i = 0; i < 9; ++i) calib.R0_rect(i / 3, i % 3) = values[static_cast<std::size_t>(i)];
        } else if (values.size() == 12 && (key.rfind("P", 0) == 0 || key.rfind("Tr", 0) == 0)) {
            if (key.size() == 2 && key[1] >= '0' && key[1] <= '3') calib.P[static_cast<std::size_t>(key[1] - '0')] = rows34(values);
            else if (key == "Tr_velo_to_cam") calib.velo_to_cam = rows34(values);
            else if (key == "Tr_imu_to_velo") calib.imu_to_velo = rows34(values);
        }
    }
    return calib;
}

void write_calibration_file(const fs::path& path, const KittiCalibration& calib) {
    io::write_replacing(path, [&](std::ostream& out) {
        char number[40];
        auto line = [&](const char* key, const double* values, int count) {
            out << key << ':';
            for (int i = 0; i < count; ++i) {
                std::snprintf(number, sizeof number, " %.12e", values[i]);
                out << number;
            }
            out << '\n';
        };
        auto row_major = [](const auto& m) {
            std::vector<double> v;
            for (int r = 0; r < m.rows(); ++r)
                for (int c = 0; c < m.cols(); ++c) v.push_back(m(r, c));
            return v;
        };
        for (int i = 0; i < 4; ++i) {
            const auto v = row_major(calib.P[static_cast<std::size_t>(i)]);
            line(("P" + std::to_string(i)).c_str(), v.data(), 12);
        }
        const auto r = row_major(calib.R0_rect);
        line("R0_rect", r.data(), 9);
        const auto t = row_major(calib.velo_to_cam);
        line("Tr_velo_to_cam", t.data(), 12);
        if (calib.imu_to_velo) {
            const auto imu = row_major(*calib.imu_to_velo);
            line("Tr_imu_to_velo", imu.data(), 12);
        }
    });
}

bool has_camera(const KittiCalibration& calib) {
    const Matrix34 identity = flat();
    // np.allclose(P2, flat): |a - b| <= 1e-8 + 1e-5 * |b|
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c)
            if (std::abs(calib.P[2](r, c) - identity(r, c)) > 1e-8 + 1e-5 * std::abs(identity(r, c))) return true;
    return false;
}

Eigen::Matrix4d rectified(const KittiCalibration& calib) {
    Eigen::Matrix4d rect = Eigen::Matrix4d::Identity(), link = Eigen::Matrix4d::Identity();
    rect.block<3, 3>(0, 0) = calib.R0_rect;
    link.block<3, 4>(0, 0) = calib.velo_to_cam;
    return rect * link;
}

}  // namespace mapbarber::frames
