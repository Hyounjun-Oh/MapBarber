// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/export/standard.hpp"

#include <algorithm>
#include <fstream>

#include "mapbarber/datasets/kitti.hpp"
#include "mapbarber/datasets/nuscenes.hpp"
#include "mapbarber/export/semantic_kitti.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::exporting {

namespace fs = std::filesystem;

labels::ClassList classes_of(const frames::Sequence& sequence) {
    std::error_code ec;
    if (fs::is_regular_file(sequence.class_file(), ec)) return labels::ClassList::load(sequence.class_file());
    if (auto own = sequence.dataset_classes()) return *own;
    return labels::ClassList(sequence.layout() != frames::Layout::Folder ? "semantickitti" : "blank");
}

std::vector<labels::Box> boxes_of(const frames::Sequence& sequence, std::size_t index, labels::ClassList& classes) {
    std::error_code ec;
    if (fs::is_regular_file(sequence.box_path(index), ec)) return labels::load_boxes(sequence.box_path(index));
    labels::Resolver resolve(classes);
    return sequence.ground_truth(index, resolve);
}

ExportSummary export_standard(const frames::Sequence& sequence, labels::ClassList& classes, const Wanted& wanted,
                              const fs::path& folder, double accept) {
    Source files;
    files.labels = [&](std::size_t key, std::size_t, std::size_t&) { return sequence.labels(key); };
    files.boxes = [&](std::size_t key) { return boxes_of(sequence, key, classes); };
    return export_standard(sequence, classes, wanted, folder, accept, files);
}

ExportSummary export_standard(const frames::Sequence& sequence, labels::ClassList& classes, const Wanted& wanted,
                              const fs::path& folder, double accept, const Source& source) {
    const fs::path target = fs::weakly_canonical(fs::absolute(folder));
    for (const auto& scan : sequence.paths())
        for (const fs::path& at : {fs::weakly_canonical(scan), fs::absolute(scan).lexically_normal()})  // linked scans: both places
            if (std::mismatch(target.begin(), target.end(), at.begin(), at.end()).first == target.end())
                throw std::runtime_error(target.string() + " holds the scans themselves; choose another folder to export to");
    ExportSummary summary;
    const std::size_t count = sequence.size();
    std::vector<std::vector<labels::Box>> all_boxes(count);
    for (std::size_t key = 0; key < count; ++key) all_boxes[key] = source.boxes(key);  // classes settle first
    auto sure = [&](const labels::Box& box) {
        return wanted.pending || box.extra.value("key", false) || box.extra.value("accepted", false) || box.extra.value("score", 1.0) >= accept;
    };
    std::optional<SemanticKittiWriter> semantic;
    if (wanted.semantic) semantic.emplace(folder);
    std::optional<datasets::nuscenes::Writer> scene;
    if (wanted.nuscenes) {
        std::string name = sequence.title();
        std::replace(name.begin(), name.end(), ' ', '-');
        scene.emplace(folder / "nuscenes", classes, &sequence, name);
    }
    for (std::size_t key = 0; key < count; ++key) {  // points, frame by frame: only one frame is in memory at a time
        if (source.progress) source.progress(key, count);
        const auto table = sequence.load(key);
        const auto own = source.labels(key, table.size(), summary.points_left_out);
        const std::string& name = sequence.names()[key];
        const io::Field* field = table.synthetic ? nullptr : table.find("intensity");
        auto xyz = memory::Buffer<double>::uninitialized(3 * table.size(), memory::Category::Scratch);
        auto intensity = memory::Buffer<float>::uninitialized(field ? table.size() : 0, memory::Category::Scratch);
        for (std::size_t p = 0; p < table.size(); ++p) {
            for (int a = 0; a < 3; ++a) xyz[3 * p + static_cast<std::size_t>(a)] = table.coordinate(p, a);
            if (field) intensity[p] = static_cast<float>(table.get(p, *field));
        }
        if (wanted.pcdet) {
            fs::create_directories(folder / "openpcdet" / "points");
            pcdet_points(folder / "openpcdet" / "points" / (name + ".npy"), xyz.span(), intensity.span());
        }
        if (scene) {
            std::vector<labels::Box> found;
            for (const auto& box : all_boxes[key])
                if (sure(box)) found.push_back(box);
            scene->add(key, name, xyz.span(), &table, own.cls.span(), own.inst.span(), found,
                       sequence.poses() ? (*sequence.poses())[key] : Eigen::Matrix4d::Identity());
        }
        if (semantic) {
            semantic->add(name, xyz.span(), intensity.span(), own.cls.span(), own.inst.span());
        } else if (wanted.kitti) {
            fs::create_directories(folder / "velodyne");
            const auto cloud = kitti_scan(xyz.span(), intensity.span());
            io::write_replacing(folder / "velodyne" / (name + ".bin"), [&](std::ostream& out) {
                out.write(reinterpret_cast<const char*>(cloud.data()), static_cast<std::streamsize>(cloud.size() * 4));
            });
        }
        ++summary.frames;
    }
    if (semantic) semantic->finish(classes, sequence.poses());
    std::vector<std::pair<int, labels::Box>> rows;
    std::vector<std::pair<int, datasets::kitti::Row>> kept;
    for (std::size_t key = 0; key < count; ++key) {
        std::vector<labels::Box> found;
        for (const auto& box : all_boxes[key])
            if (sure(box)) found.push_back(box);
        summary.boxes_left_out += all_boxes[key].size() - found.size();
        summary.boxes += found.size();
        for (const auto& box : found) rows.emplace_back(static_cast<int>(key), box);
        const auto dont_care = sequence.kept_rows(key);
        for (const auto& tokens : dont_care) kept.emplace_back(static_cast<int>(key), tokens);
        const std::string& name = sequence.names()[key];
        if (wanted.kitti) {
            fs::create_directories(folder / "label_2");
            fs::create_directories(folder / "calib");
            const auto calib = sequence.kitti_calibration(key);
            datasets::kitti::write_objects(folder / "label_2" / (name + ".txt"), found, classes, calib, dont_care, sequence.image_size(key));
            frames::write_calibration_file(folder / "calib" / (name + ".txt"), calib);
        }
        if (wanted.pcdet) {
            fs::create_directories(folder / "openpcdet" / "labels");
            pcdet_boxes(folder / "openpcdet" / "labels" / (name + ".txt"), found, classes);
        }
    }
    for (const auto& [on, base] : {std::pair{wanted.kitti, folder}, std::pair{wanted.pcdet, folder / "openpcdet"}}) {
        if (!on) continue;
        fs::create_directories(base / "ImageSets");
        io::write_replacing(base / "ImageSets" / "train.txt", [&](std::ostream& out) {
            for (const auto& name : sequence.names()) out << name << '\n';
        });
    }
    if (wanted.tracking) {
        fs::create_directories(folder / "tracking" / "label_02");
        fs::create_directories(folder / "tracking" / "calib");
        const auto calib = sequence.kitti_calibration();
        datasets::kitti::write_tracking(folder / "tracking" / "label_02" / "0000.txt", rows, classes, calib, kept);
        frames::write_calibration_file(folder / "tracking" / "calib" / "0000.txt", calib);
    }
    if (wanted.tracklets) datasets::kitti::write_tracklets(folder / "tracklet_labels.xml", rows, classes);
    if (scene) {
        scene->finish();
        summary.renamed.assign(scene->renamed().begin(), scene->renamed().end());
    }
    return summary;
}

}  // namespace mapbarber::exporting
