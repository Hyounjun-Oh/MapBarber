// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// KITTI datasets and the SemanticKITTI / OpenPCDet exports against tests/golden/datasets, made by the Python version.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/datasets/kitti.hpp"
#include "mapbarber/datasets/open.hpp"
#include "mapbarber/export/semantic_kitti.hpp"
#include "mapbarber/export/standard.hpp"
#include "mapbarber/memory/ledger.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;  // keeps key order, as Python dicts do
using ojson = nlohmann::ordered_json;

namespace {
const fs::path kSets = fs::path(MAPBARBER_GOLDEN_DIR) / "datasets";

json expected() {
    std::ifstream in(kSets / "expected.json");
    return json::parse(in);
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
fs::path scratch() {
    auto folder = fs::temp_directory_path() / "mapbarber_datasets_test";
    fs::remove_all(folder);
    fs::create_directories(folder);
    return folder;
}
std::string rel(const fs::path& p) { return fs::relative(p, kSets).string(); }

void same_box(const labels::Box& box, const json& want) {
    CHECK(box.cls == want["class"].get<int>());
    CHECK(box.instance == want["instance"].get<std::uint32_t>());
    for (int a = 0; a < 3; ++a) {
        CHECK(std::abs(box.center[a] - want["center"][a].get<double>()) < 1e-12);
        CHECK(std::abs(box.size[a] - want["size"][a].get<double>()) < 1e-12);
    }
    CHECK(std::abs(box.yaw - want["yaw"].get<double>()) < 1e-12);
    CHECK(box.extra["key"] == true);
    const auto& source = box.extra["source"];
    for (const auto& [key, value] : want["source"].items()) {
        INFO("source." << key);
        REQUIRE(source.contains(key));
        if (key == "geometry") {
            for (std::size_t i = 0; i < 7; ++i) CHECK(std::abs(source[key][i].get<double>() - value[i].get<double>()) < 1e-12);
        } else {
            CHECK(source[key] == value);
        }
    }
    // the same keys in the same order, so a box file written from it matches Python's
    std::vector<std::string> mine, theirs;
    for (const auto& [key, _] : box.extra["source"].items()) mine.push_back(key);
    for (const auto& [key, _] : want["source"].items()) theirs.push_back(key);
    CHECK(mine == theirs);
}

labels::Box box_from(const json& j) {
    labels::Box box;
    box.cls = j["class"].get<std::uint16_t>();
    box.instance = j["instance"].get<std::uint32_t>();
    for (int a = 0; a < 3; ++a) box.center[a] = j["center"][a].get<double>(), box.size[a] = j["size"][a].get<double>();
    box.yaw = j["yaw"].get<double>();
    return box;
}

void same_matrix(const auto& m, const json& want) {
    std::vector<double> flat;
    for (const auto& row : want) {
        if (row.is_array()) for (const auto& v : row) flat.push_back(v.get<double>());
        else flat.push_back(row.get<double>());
    }
    REQUIRE(static_cast<std::size_t>(m.size()) == flat.size());
    for (int r = 0; r < m.rows(); ++r)
        for (int c = 0; c < m.cols(); ++c) CHECK(m(r, c) == flat[static_cast<std::size_t>(r * m.cols() + c)]);
}
}  // namespace

TEST_CASE("dataset folders are found as in Python") {
    const auto all = expected();
    for (const auto& [path, want] : all["find"].items()) {
        INFO(path);
        const auto found = datasets::kitti::find(fs::absolute(kSets / path).lexically_normal());
        if (want.is_null()) {
            CHECK_FALSE(found.has_value());
        } else {
            REQUIRE(found.has_value());
            CHECK(rel(found->root) == want["root"].get<std::string>());
            CHECK(found->parts == want["parts"].get<std::vector<std::string>>());
            CHECK(found->chosen == (want["chosen"].is_null() ? std::nullopt : std::optional<std::string>(want["chosen"].get<std::string>())));
        }
        CHECK(datasets::parts((kSets / path).string()) == all["parts"][path].get<std::vector<std::string>>());
    }
}

TEST_CASE("KITTI sequences open as in Python: hooks, calibration, ground truth, kept rows") {
    const auto all = expected();
    for (const auto& [key, want] : all["sequences"].items()) {
        INFO(key);
        auto [folder, part] = datasets::split(want["path"].get<std::string>());
        const auto sequence = datasets::open_sequence(datasets::join((kSets / folder).string(), part));
        CHECK(sequence->dataset() == want["dataset"].get<std::string>());
        CHECK(sequence->title() == want["title"].get<std::string>());
        CHECK(std::string(frames::layout_name(sequence->layout())) == want["layout"].get<std::string>());
        CHECK(sequence->names() == want["names"].get<std::vector<std::string>>());
        CHECK(rel(sequence->work_folder()) == want["work_folder"].get<std::string>());
        CHECK(rel(sequence->label_path(0)) == want["label_path"].get<std::string>());
        CHECK(rel(sequence->box_path(0)) == want["box_path"].get<std::string>());
        CHECK(rel(sequence->class_file()) == want["class_file"].get<std::string>());
        CHECK(sequence->pose_source() == (want["pose_source"].is_null() ? "" : want["pose_source"].get<std::string>()));
        if (want["poses"].is_null()) {
            CHECK_FALSE(sequence->poses().has_value());
        } else {
            REQUIRE(sequence->poses().has_value());
            for (std::size_t i = 0; i < sequence->size(); ++i)
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c) CHECK(std::abs((*sequence->poses())[i](r, c) - want["poses"][i][r][c].get<double>()) < 1e-9);
        }
        const auto calib = sequence->kitti_calibration(0);
        for (int i = 0; i < 4; ++i) same_matrix(calib.P[static_cast<std::size_t>(i)], want["calibration"]["P" + std::to_string(i)]);
        same_matrix(calib.R0_rect, want["calibration"]["R0_rect"]);
        same_matrix(calib.velo_to_cam, want["calibration"]["Tr_velo_to_cam"]);
        CHECK(calib.imu_to_velo.has_value() == want["calibration"].contains("Tr_imu_to_velo"));
        CHECK(calib.s_rect_02.has_value() == want["calibration"].contains("S_rect_02"));
        const auto size = sequence->image_size(0);
        if (want["image_size"].is_null()) CHECK_FALSE(size.has_value());
        else CHECK(*size == want["image_size"].get<std::array<int, 2>>());
        if (want["dataset_classes"].is_null()) CHECK_FALSE(sequence->dataset_classes().has_value());
        else CHECK(sequence->dataset_classes()->dumps() == want["dataset_classes"].get<std::string>());
        labels::ClassList classes = sequence->dataset_classes().value_or(labels::ClassList(key == "raw" ? "semantickitti" : "blank"));
        labels::Resolver resolve(classes);
        for (std::size_t i = 0; i < sequence->size(); ++i) {
            INFO("frame " << i);
            const auto boxes = sequence->ground_truth(i, resolve);
            REQUIRE(boxes.size() == want["boxes"][i].size());
            for (std::size_t b = 0; b < boxes.size(); ++b) same_box(boxes[b], want["boxes"][i][b]);
            CHECK(sequence->kept_rows(i) == want["kept"][i].get<std::vector<std::vector<std::string>>>());
        }
        CHECK(classes.dumps() == want["classes_after"].get<std::string>());
    }
}

TEST_CASE("KITTI label, calibration and tracklet files are written as in Python") {
    const auto all = expected();
    const auto folder = scratch();
    namespace k = datasets::kitti;
    {  // object
        const auto sequence = datasets::open_sequence((kSets / "kitti_object" / "training").string());
        auto classes = *sequence->dataset_classes();
        labels::Resolver resolve(classes);
        auto boxes = sequence->ground_truth(0, resolve);
        const auto calib = sequence->kitti_calibration(0);
        k::write_objects(folder / "round_trip.txt", boxes, classes, calib, sequence->kept_rows(0), sequence->image_size(0));
        CHECK(bytes_of(folder / "round_trip.txt") == bytes_of(kSets / "object_round_trip.txt"));
        CHECK(bytes_of(folder / "round_trip.txt") == bytes_of(kSets / "kitti_object" / "training" / "label_2" / "000000.txt"));
        boxes[0].center[0] += 2.0, boxes[0].yaw += 0.3;
        k::write_objects(folder / "moved.txt", boxes, classes, calib, sequence->kept_rows(0), sequence->image_size(0));
        CHECK(bytes_of(folder / "moved.txt") == bytes_of(kSets / "object_moved.txt"));
        k::write_objects(folder / "no_camera.txt", boxes, classes);
        CHECK(bytes_of(folder / "no_camera.txt") == bytes_of(kSets / "object_no_camera.txt"));
        frames::write_calibration_file(folder / "calib.txt", calib);
        CHECK(bytes_of(folder / "calib.txt") == bytes_of(kSets / "object_calib.txt"));
        for (const auto& item : all["image_boxes"]) {
            const auto box = box_from(item["box"]);
            const auto area = k::image_box(box, frames::rectified(calib), calib);
            if (item["area"].is_null()) {
                CHECK_FALSE(area.has_value());
            } else {
                REQUIRE(area.has_value());
                for (int i = 0; i < 4; ++i) CHECK(std::abs((*area)[static_cast<std::size_t>(i)] - item["area"][i].get<double>()) < 1e-9);
            }
        }
    }
    {  // tracking
        const auto sequence = datasets::open_sequence(datasets::join((kSets / "kitti_tracking" / "training").string(), "0000"));
        auto classes = *sequence->dataset_classes();
        labels::Resolver resolve(classes);
        std::vector<std::pair<int, labels::Box>> rows;
        std::vector<std::pair<int, k::Row>> kept;
        for (std::size_t i = 0; i < sequence->size(); ++i) {
            for (auto& box : sequence->ground_truth(i, resolve)) rows.emplace_back(static_cast<int>(i), std::move(box));
            for (auto& tokens : sequence->kept_rows(i)) kept.emplace_back(static_cast<int>(i), std::move(tokens));
        }
        k::write_tracking(folder / "tracking.txt", rows, classes, sequence->kitti_calibration(), kept);
        CHECK(bytes_of(folder / "tracking.txt") == bytes_of(kSets / "tracking_round_trip.txt"));
        CHECK(bytes_of(folder / "tracking.txt") == bytes_of(kSets / "kitti_tracking" / "training" / "label_02" / "0000.txt"));
        for (auto& c : rows[3].second.center) c += 0.5;
        k::write_tracking(folder / "tracking_moved.txt", rows, classes, sequence->kitti_calibration(), kept);
        CHECK(bytes_of(folder / "tracking_moved.txt") == bytes_of(kSets / "tracking_moved.txt"));
    }
    {  // raw tracklets, calibration, SemanticKITTI and OpenPCDet
        const auto sequence = datasets::open_sequence((kSets / "raw" / "2011_09_26" / "2011_09_26_drive_0001_sync").string());
        labels::ClassList classes("semantickitti");
        labels::Resolver resolve(classes);
        std::vector<std::pair<int, labels::Box>> rows;
        std::vector<std::vector<labels::Box>> per_frame;
        for (std::size_t i = 0; i < sequence->size(); ++i) {
            per_frame.push_back(sequence->ground_truth(i, resolve));
            for (const auto& box : per_frame.back()) rows.emplace_back(static_cast<int>(i), box);
        }
        k::write_tracklets(folder / "tracklets.xml", rows, classes);
        CHECK(bytes_of(folder / "tracklets.xml") == bytes_of(kSets / "tracklets_round_trip.xml"));
        std::vector<std::pair<int, labels::Box>> fresh;
        for (int i = 0; i < 3; ++i)
            fresh.emplace_back(i, box_from({{"class", 10}, {"instance", 7}, {"center", {1.0 + i, 2.0, -0.5}}, {"size", {4.0, 1.8, 1.5}}, {"yaw", 0.2 * i}}));
        fresh.emplace_back(2, box_from({{"class", 30}, {"instance", 0}, {"center", {5.0, 5.0, -0.8}}, {"size", {0.6, 0.6, 1.8}}, {"yaw", 0.0}}));
        auto both = rows;
        both.insert(both.end(), fresh.begin(), fresh.end());
        k::write_tracklets(folder / "tracklets_fresh.xml", both, classes);
        CHECK(bytes_of(folder / "tracklets_fresh.xml") == bytes_of(kSets / "tracklets_fresh.xml"));
        frames::write_calibration_file(folder / "raw_calib.txt", sequence->kitti_calibration());
        CHECK(bytes_of(folder / "raw_calib.txt") == bytes_of(kSets / "raw_calib.txt"));

        exporting::SemanticKittiWriter writer(folder / "semantic");
        for (std::size_t i = 0; i < sequence->size(); ++i) {
            const auto table = sequence->load(i);
            std::vector<double> xyz;
            std::vector<float> intensity;
            std::vector<std::uint16_t> cls;
            std::vector<std::uint32_t> inst;
            const io::Field* field = table.find("intensity");
            for (std::size_t p = 0; p < table.size(); ++p) {
                for (int a = 0; a < 3; ++a) xyz.push_back(table.coordinate(p, a));
                intensity.push_back(static_cast<float>(table.get(p, *field)));
                const std::uint16_t c = std::array<std::uint16_t, 5>{0, 10, 30, 40, 1}[(p + i) % 5];
                cls.push_back(c);
                inst.push_back(static_cast<std::uint32_t>((p % 3) * (c == 10 || c == 30)));
            }
            writer.add(sequence->names()[i], xyz, intensity, cls, inst);
        }
        CHECK(writer.finish(classes, sequence->poses()) == all["writes"]["semantic_frames"].get<std::size_t>());
        for (const auto& entry : fs::recursive_directory_iterator(kSets / "export_semantic")) {
            if (!entry.is_regular_file()) continue;
            INFO(entry.path().filename());
            const fs::path mine = folder / "semantic" / fs::relative(entry.path(), kSets / "export_semantic");
            if (entry.path().filename() != "poses.txt") {
                CHECK(bytes_of(mine) == bytes_of(entry.path()));
                continue;
            }
            // Poses come from matrix inverses and products, which numpy (LAPACK) and Eigen round differently in the
            // last bits (about 1e-10 m here); written with 9 significant digits a value may end one digit apart.
            std::ifstream a(mine), b(entry.path());
            double x, y;
            std::size_t values = 0;
            while (b >> y) {
                REQUIRE(static_cast<bool>(a >> x));
                CHECK(std::abs(x - y) <= 1e-8 * std::max(1.0, std::abs(y)));
                ++values;
            }
            CHECK(values == 3 * 12);
        }
        const auto table = sequence->load(0);
        std::vector<double> xyz;
        std::vector<float> intensity;
        for (std::size_t p = 0; p < table.size(); ++p) {
            for (int a = 0; a < 3; ++a) xyz.push_back(table.coordinate(p, a));
            intensity.push_back(static_cast<float>(table.get(p, *table.find("intensity"))));
        }
        exporting::pcdet_points(folder / "points.npy", xyz, intensity);
        CHECK(bytes_of(folder / "points.npy") == bytes_of(kSets / "pcdet_points.npy"));
        std::vector<labels::Box> labelled = per_frame[1];
        labelled.push_back(fresh[0].second), labelled.push_back(fresh[3].second);
        exporting::pcdet_boxes(folder / "labels.txt", labelled, classes);
        CHECK(bytes_of(folder / "labels.txt") == bytes_of(kSets / "pcdet_labels.txt"));
        CHECK(exporting::class_config(classes, {{0, 7}, {10, 30}, {30, 3}, {40, 60}}) == all["class_config"].get<std::string>());
    }
    {  // class names mapped to KITTI's
        labels::ClassList classes("semantickitti");
        std::vector<labels::Box> boxes;
        for (const auto& [c, i, cx, cy, cz, l, w, h, yaw] : {std::tuple{30, 1, 8.0, 1.0, -0.8, 0.6, 0.6, 1.8, 0.2},
                                                            std::tuple{40, 2, 8.0, 1.0, -0.8, 0.6, 0.6, 1.8, 0.2},
                                                            std::tuple{31, 3, -5.0, 3.0, -0.6, 1.8, 0.6, 1.7, -2.9}}) {
            labels::Box box;
            box.cls = static_cast<std::uint16_t>(c), box.instance = static_cast<std::uint32_t>(i);
            box.center = {cx, cy, cz}, box.size = {l, w, h}, box.yaw = yaw;
            boxes.push_back(box);
        }
        k::write_objects(folder / "mapped.txt", boxes, classes);
        CHECK(bytes_of(folder / "mapped.txt") == bytes_of(kSets / "object_mapped.txt"));
    }
    fs::remove_all(folder);
}

TEST_CASE("class names across taxonomies as in Python") {
    const auto all = expected();
    for (const auto& [name, targets] : all["names"].items())
        for (const auto& [taxonomy, value] : targets.items()) {
            INFO(name << " -> " << taxonomy);
            const auto got = labels::target_name(name, taxonomy);
            if (value.is_null()) CHECK_FALSE(got.has_value());
            else CHECK(got == value.get<std::string>());
        }
    labels::ClassList classes("semantickitti");
    labels::Resolver resolve(classes);
    for (const auto& pair : all["resolved"]) {
        INFO(pair[0].get<std::string>());
        CHECK(resolve(pair[0].get<std::string>()) == pair[1].get<int>());
    }
}

TEST_CASE("standard export writes every layout and gives the datasets' own labels back unchanged") {
    const auto folder = scratch();
    exporting::Wanted wanted;
    wanted.tracklets = true;
    auto run = [&](const std::string& path, const fs::path& out) {
        const auto sequence = datasets::open_sequence(path);
        auto classes = exporting::classes_of(*sequence);
        const auto before = memory::Ledger::instance().total();
        const auto summary = exporting::export_standard(*sequence, classes, wanted, out);
        CHECK(memory::Ledger::instance().total() == before);  // per-frame buffers are all given back
        CHECK(summary.frames == sequence->size());
        return summary;
    };
    const fs::path object = kSets / "kitti_object" / "training";
    CHECK(run(object.string(), folder / "object").boxes == 2);
    CHECK(bytes_of(folder / "object" / "label_2" / "000000.txt") == bytes_of(object / "label_2" / "000000.txt"));
    CHECK(bytes_of(folder / "object" / "label_2" / "000001.txt").empty());
    CHECK(bytes_of(folder / "object" / "calib" / "000000.txt") == bytes_of(kSets / "object_calib.txt"));
    CHECK(bytes_of(folder / "object" / "ImageSets" / "train.txt") == "000000\n000001\n");
    CHECK(bytes_of(folder / "object" / "openpcdet" / "ImageSets" / "train.txt") == "000000\n000001\n");
    CHECK(fs::file_size(folder / "object" / "velodyne" / "000001.bin") == fs::file_size(object / "velodyne" / "000001.bin"));
    CHECK(fs::file_size(folder / "object" / "labels" / "000001.label") * 4 == fs::file_size(object / "velodyne" / "000001.bin"));
    CHECK(fs::is_regular_file(folder / "object" / "openpcdet" / "points" / "000001.npy"));
    CHECK(fs::is_regular_file(folder / "object" / "semantic-kitti.yaml"));

    const fs::path tracking = kSets / "kitti_tracking" / "training";
    CHECK(run(datasets::join(tracking.string(), "0000"), folder / "tracking").boxes == 6);
    CHECK(bytes_of(folder / "tracking" / "tracking" / "label_02" / "0000.txt") == bytes_of(tracking / "label_02" / "0000.txt"));
    CHECK(fs::is_regular_file(folder / "tracking" / "poses.txt"));

    const fs::path raw = kSets / "raw" / "2011_09_26" / "2011_09_26_drive_0001_sync";
    CHECK(run(raw.string(), folder / "raw").boxes == 3);
    CHECK(bytes_of(folder / "raw" / "tracklet_labels.xml") == bytes_of(kSets / "tracklets_round_trip.xml"));
    CHECK(bytes_of(folder / "raw" / "calib" / "0000000001.txt") == bytes_of(kSets / "raw_calib.txt"));
    fs::remove_all(folder);
}
