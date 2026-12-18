// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/export/semantic_kitti.hpp"

#include <cstdio>

#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::exporting {

namespace fs = std::filesystem;

std::string class_config(const labels::ClassList& classes, const std::map<std::uint16_t, std::size_t>& counts) {
    const auto numbers = classes.numbers();
    std::vector<std::uint16_t> kept;
    for (const auto number : numbers)
        if (classes.find(number)->role != labels::Role::Ignore) kept.push_back(number);
    std::map<std::uint16_t, std::size_t> train = {{0, 0}};
    for (const auto number : numbers) train[number] = 0;
    for (std::size_t i = 0; i < kept.size(); ++i) train[kept[i]] = i + 1;
    std::size_t total = 0;
    for (const auto& [_, n] : counts) total += n;
    total = std::max<std::size_t>(total, 1);
    std::string out = "# Written by MapBarber in the layout of semantic-kitti.yaml\nlabels:\n  0: \"unlabeled\"\n";
    for (const auto number : numbers) out += "  " + std::to_string(number) + ": \"" + classes.name(number) + "\"\n";
    out += "color_map: # bgr\n  0: [0, 0, 0]\n";
    for (const auto number : numbers) {
        const auto rgb = classes.rgb(number);
        out += "  " + std::to_string(number) + ": [" + std::to_string(rgb[2]) + ", " + std::to_string(rgb[1]) + ", " + std::to_string(rgb[0]) + "]\n";
    }
    out += "content: # share of points per class\n";
    std::vector<std::uint16_t> all = {0};
    all.insert(all.end(), numbers.begin(), numbers.end());
    char share[64];
    for (const auto number : all) {
        const auto it = counts.find(number);
        std::snprintf(share, sizeof share, "%.10f", static_cast<double>(it == counts.end() ? 0 : it->second) / static_cast<double>(total));
        out += "  " + std::to_string(number) + ": " + share + "\n";
    }
    out += "learning_map:\n";
    for (const auto number : all) out += "  " + std::to_string(number) + ": " + std::to_string(train[number]) + "\n";
    out += "learning_map_inv:\n  0: 0\n";
    for (std::size_t i = 0; i < kept.size(); ++i) out += "  " + std::to_string(i + 1) + ": " + std::to_string(kept[i]) + "\n";
    out += "learning_ignore:\n  0: True\n";
    for (std::size_t i = 0; i < kept.size(); ++i) out += "  " + std::to_string(i + 1) + ": False\n";
    return out;
}

SemanticKittiWriter::SemanticKittiWriter(fs::path folder) : folder_(std::move(folder)) {
    fs::create_directories(folder_ / "velodyne");
    fs::create_directories(folder_ / "labels");
}

void SemanticKittiWriter::add(const std::string& name, std::span<const double> xyz, std::span<const float> intensity,
                              std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst) {
    const std::size_t n = xyz.size() / 3;
    const auto cloud = kitti_scan(xyz, intensity);
    io::write_replacing(folder_ / "velodyne" / (name + ".bin"), [&](std::ostream& out) {
        out.write(reinterpret_cast<const char*>(cloud.data()), static_cast<std::streamsize>(cloud.size() * 4));
    });
    io::write_replacing(folder_ / "labels" / (name + ".label"), [&](std::ostream& out) {
        auto packed = memory::Buffer<std::uint32_t>::uninitialized(n, memory::Category::Scratch);
        for (std::size_t p = 0; p < n; ++p) packed[p] = (static_cast<std::uint32_t>(cls[p]) & 0xFFFF) | ((inst[p] & 0xFFFF) << 16);
        out.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(n * 4));
    });
    for (std::size_t p = 0; p < n; ++p) ++counts_[cls[p]];
    ++written_;
}

std::size_t SemanticKittiWriter::finish(const labels::ClassList& classes, const std::optional<frames::Poses>& poses) {
    if (poses) {
        io::write_replacing(folder_ / "poses.txt", [&](std::ostream& out) {
            char number[40];
            for (const auto& pose : *poses) {
                for (int i = 0; i < 12; ++i) {
                    std::snprintf(number, sizeof number, "%.9g", pose(i / 4, i % 4));
                    out << (i ? " " : "") << number;
                }
                out << '\n';
            }
        });
        io::write_replacing(folder_ / "calib.txt", [&](std::ostream& out) {
            const char* flat = "1 0 0 0 0 1 0 0 0 0 1 0";
            for (int i = 0; i < 4; ++i) out << 'P' << i << ": " << flat << '\n';
            out << "Tr: " << flat << '\n';
        });
    }
    io::write_replacing(folder_ / "semantic-kitti.yaml", [&](std::ostream& out) { out << class_config(classes, counts_); });
    return written_;
}

memory::Buffer<float> kitti_scan(std::span<const double> xyz, std::span<const float> intensity) {
    const std::size_t n = xyz.size() / 3;
    auto cloud = memory::Buffer<float>::uninitialized(4 * n, memory::Category::Scratch);
    for (std::size_t p = 0; p < n; ++p) {
        for (std::size_t a = 0; a < 3; ++a) cloud[4 * p + a] = static_cast<float>(xyz[3 * p + a]);
        cloud[4 * p + 3] = intensity.empty() ? 0.0f : intensity[p];
    }
    return cloud;
}

void pcdet_points(const fs::path& path, std::span<const double> xyz, std::span<const float> intensity) {
    const auto cloud = kitti_scan(xyz, intensity);
    io::write_replacing(path, [&](std::ostream& out) { io::write_npy_matrix(out, xyz.size() / 3, 4, io::Scalar::F4, cloud.data()); });
}

void pcdet_boxes(const fs::path& path, const std::vector<labels::Box>& boxes, const labels::ClassList& classes) {
    io::write_replacing(path, [&](std::ostream& out) {
        char number[64];
        for (const auto& box : boxes) {
            const double values[7] = {box.center[0], box.center[1], box.center[2], box.size[0], box.size[1], box.size[2], box.yaw};
            for (int i = 0; i < 7; ++i) {
                std::snprintf(number, sizeof number, "%.4f", values[i]);
                out << (i ? " " : "") << number;
            }
            const std::string name = classes.name(box.cls);  // named: split() returns views into it
            std::string token;
            for (const auto word : io::text::split(name)) token += (token.empty() ? "" : "_") + std::string(word);
            out << ' ' << (token.empty() ? "object" : token) << '\n';
        }
    });
}

}  // namespace mapbarber::exporting
