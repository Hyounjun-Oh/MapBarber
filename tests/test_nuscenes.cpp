// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// nuScenes reading and writing, MD5 tokens and .npz archives against tests/golden/nuscenes, made by the Python version.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/datasets/nuscenes.hpp"
#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/md5.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/memory/ledger.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {
const fs::path kNs = fs::path(MAPBARBER_GOLDEN_DIR) / "nuscenes";
const fs::path kRaw = fs::path(MAPBARBER_GOLDEN_DIR) / "datasets" / "raw" / "2011_09_26" / "2011_09_26_drive_0001_sync";

json expected() {
    std::ifstream in(kNs / "expected.json");
    return json::parse(in);
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
std::string rel(const fs::path& p) { return fs::relative(p, kNs).string(); }

// Same structure, keys in the same order, same strings / integers / booleans; floats within `tolerance` (relative
// above 1). Differences are collected as text.
void compare(const json& a, const json& b, double tolerance, const std::string& where, std::vector<std::string>& out) {
    if (a.is_number_float() || b.is_number_float()) {
        if (!(a.is_number_float() && b.is_number_float()) ||
            std::abs(a.get<double>() - b.get<double>()) > tolerance * std::max(1.0, std::abs(b.get<double>())))
            out.push_back(where + ": " + a.dump() + " vs " + b.dump());
        return;
    }
    if (a.type() != b.type() && !(a.is_number_integer() && b.is_number_integer())) {
        out.push_back(where + ": " + a.dump() + " vs " + b.dump());
        return;
    }
    if (a.is_object()) {
        std::vector<std::string> ka, kb;
        for (const auto& [k, _] : a.items()) ka.push_back(k);
        for (const auto& [k, _] : b.items()) kb.push_back(k);
        if (ka != kb) {
            out.push_back(where + ": keys " + json(ka).dump() + " vs " + json(kb).dump());
            return;
        }
        for (const auto& k : ka) compare(a[k], b[k], tolerance, where + "." + k, out);
    } else if (a.is_array()) {
        if (a.size() != b.size()) {
            out.push_back(where + ": " + std::to_string(a.size()) + " vs " + std::to_string(b.size()) + " items");
            return;
        }
        for (std::size_t i = 0; i < a.size(); ++i) compare(a[i], b[i], tolerance, where + "[" + std::to_string(i) + "]", out);
    } else if (a != b) {
        out.push_back(where + ": " + a.dump() + " vs " + b.dump());
    }
}

// The same arrays. How small they are packed is up to the zlib at hand, so the files themselves may differ.
void same_archive(const fs::path& mine, const fs::path& theirs) {
    const auto names = io::zip_names(theirs);
    REQUIRE(io::zip_names(mine) == names);
    for (const auto& entry : names) {
        const std::string array = entry.substr(0, entry.rfind(".npy"));
        const auto a = io::read_npz(mine, array), b = io::read_npz(theirs, array);
        CHECK((a.type == b.type && a.shape == b.shape && std::equal(a.data.begin(), a.data.end(), b.data.begin(), b.data.end())));
    }
}

// Every file of the Python output: archives by what is in them, other binary files byte for byte; JSON byte for byte when `exact`, else as values.
void same_tree(const fs::path& mine, const fs::path& theirs, bool exact) {
    std::size_t files = 0;
    for (const auto& entry : fs::recursive_directory_iterator(theirs)) {
        if (!entry.is_regular_file()) continue;
        ++files;
        const fs::path name = fs::relative(entry.path(), theirs);
        INFO(name.string());
        REQUIRE(fs::is_regular_file(mine / name));
        if (entry.path().extension() == ".npz") {
            same_archive(mine / name, entry.path());
            continue;
        }
        if (exact || entry.path().extension() != ".json") {
            const bool same = bytes_of(mine / name) == bytes_of(entry.path());
            CHECK(same);
            continue;
        }
        std::vector<std::string> differences;
        compare(json::parse(bytes_of(mine / name)), json::parse(bytes_of(entry.path())), 1e-9, name.string(), differences);
        CHECK(differences == std::vector<std::string>{});  // floats from pose products differ in their last bits only
    }
    std::size_t mine_files = 0;
    for (const auto& entry : fs::recursive_directory_iterator(mine)) mine_files += entry.is_regular_file();
    CHECK(mine_files == files);
}

labels::Box box_from(const json& j) {
    labels::Box box;
    box.cls = j["class"].get<std::uint16_t>();
    box.instance = j["instance"].get<std::uint32_t>();
    for (int a = 0; a < 3; ++a) box.center[a] = j["center"][a].get<double>(), box.size[a] = j["size"][a].get<double>();
    box.yaw = j["yaw"].get<double>();
    return box;
}

struct Frame {
    std::vector<double> xyz;
    io::RecordTable table;
};
Frame frame_of(const frames::Sequence& sequence, std::size_t index) {
    auto table = sequence.load(index);
    std::vector<double> xyz;
    for (std::size_t p = 0; p < table.size(); ++p)
        for (int a = 0; a < 3; ++a) xyz.push_back(table.coordinate(p, a));
    return {std::move(xyz), std::move(table)};
}
}  // namespace

TEST_CASE("MD5 tokens as hashlib makes them") {
    const auto all = expected();
    for (const auto& [text, want] : all["tokens"].items()) {
        INFO(text);
        CHECK(io::md5_hex(text) == want.get<std::string>());
    }
    CHECK(io::md5_hex(std::string(1000, 'a')) == "cabe45dcc9ae5b66ba86600cca6b8ba8");
}

TEST_CASE(".npz archives: numpy's are read, and written with the same arrays") {
    const fs::path original = kNs / "nuscenes" / "panoptic" / "v1.0-mini" / "sd1_panoptic.npz";
    CHECK(io::zip_names(original) == std::vector<std::string>{"data.npy"});
    const auto data = io::read_npz(original, "data");
    REQUIRE(data.shape == std::vector<std::size_t>{300});
    CHECK(data.type == io::Scalar::U2);
    const auto want = expected()["sequences"]["first"]["labels"][1];
    for (std::size_t i = 0; i < 300; ++i) CHECK(data.value(i) == want[0][i].get<double>() * 1000 + want[1][i].get<double>());
    const fs::path again = fs::temp_directory_path() / "mapbarber_npz_test.npz";
    const std::size_t shape[1] = {300};
    io::write_npz_compressed(again, "data", shape, io::Scalar::U2, data.data.data());
    same_archive(again, original);
    fs::remove(again);
    CHECK_THROWS(io::read_npz(original, "nothing"));
}

TEST_CASE("nuScenes dataroots are found as in Python") {
    const auto all = expected();
    for (const auto& [path, want] : all["find"].items()) {
        INFO(path);
        const auto found = datasets::nuscenes::find(kNs / path);
        if (want.is_null()) {
            CHECK_FALSE(found.has_value());
        } else {
            REQUIRE(found.has_value());
            CHECK(rel(found->root) == want["root"].get<std::string>());
            CHECK(found->parts == want["parts"].get<std::vector<std::string>>());
        }
        CHECK(datasets::parts((kNs / path).string()) == all["parts"][path].get<std::vector<std::string>>());
    }
}

TEST_CASE("nuScenes scenes open as in Python: keyframes, poses, boxes, lidarseg and panoptic") {
    const auto all = expected();
    for (const auto& [key, want] : all["sequences"].items()) {
        INFO(key);
        const std::string path = key == "first" ? (kNs / "nuscenes").string() : datasets::join((kNs / "nuscenes").string(), "v1.0-mini/scene-0103");
        const auto sequence = datasets::open_sequence(path);
        const auto* scene = dynamic_cast<const datasets::nuscenes::NuScenesSequence*>(sequence.get());
        REQUIRE(scene != nullptr);
        CHECK(sequence->dataset() == want["dataset"].get<std::string>());
        CHECK(sequence->title() == want["title"].get<std::string>());
        CHECK(std::string(frames::layout_name(sequence->layout())) == want["layout"].get<std::string>());
        CHECK(sequence->names() == want["names"].get<std::vector<std::string>>());
        CHECK(rel(sequence->work_folder()) == want["work_folder"].get<std::string>());
        CHECK(rel(sequence->label_path(0)) == want["label_path"].get<std::string>());
        CHECK(rel(sequence->box_path(0)) == want["box_path"].get<std::string>());
        CHECK(sequence->pose_source() == want["pose_source"].get<std::string>());
        for (std::size_t i = 0; i < sequence->size(); ++i)
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) {
                    CHECK(std::abs((*sequence->poses())[i](r, c) - want["poses"][i][r][c].get<double>()) < 1e-9);
                    CHECK(std::abs(scene->global_pose(i)(r, c) - want["globals"][i][r][c].get<double>()) < 1e-9);
                }
        CHECK(sequence->dataset_classes()->dumps() == want["dataset_classes"].get<std::string>());
        auto classes = *sequence->dataset_classes();
        labels::Resolver resolve(classes);
        for (std::size_t i = 0; i < sequence->size(); ++i) {
            INFO("frame " << i);
            const auto boxes = sequence->ground_truth(i, resolve);
            REQUIRE(boxes.size() == want["boxes"][i].size());
            for (std::size_t b = 0; b < boxes.size(); ++b) {
                const auto& w = want["boxes"][i][b];
                CHECK(boxes[b].cls == w["class"].get<int>());
                CHECK(boxes[b].instance == w["instance"].get<std::uint32_t>());
                for (int a = 0; a < 3; ++a) {
                    CHECK(std::abs(boxes[b].center[a] - w["center"][a].get<double>()) < 1e-9);
                    CHECK(boxes[b].size[a] == w["size"][a].get<double>());
                }
                CHECK(std::abs(boxes[b].yaw - w["yaw"].get<double>()) < 1e-9);
                std::vector<std::string> differences;
                compare(boxes[b].extra["source"], w["source"], 1e-9, "source", differences);
                CHECK(differences == std::vector<std::string>{});
            }
            const auto labels = sequence->labels(i);
            CHECK(std::vector<std::uint16_t>(labels.cls.span().begin(), labels.cls.span().end()) == want["labels"][i][0].get<std::vector<std::uint16_t>>());
            CHECK(std::vector<std::uint32_t>(labels.inst.span().begin(), labels.inst.span().end()) == want["labels"][i][1].get<std::vector<std::uint32_t>>());
        }
        CHECK(classes.dumps() == want["classes_after"].get<std::string>());
    }
    CHECK_THROWS(datasets::open_sequence(datasets::join((kNs / "nuscenes").string(), "v1.0-mini/scene-9999")));
}

TEST_CASE("the nuScenes writer writes what Python's writes") {
    const auto all = expected();
    const fs::path folder = fs::temp_directory_path() / "mapbarber_nuscenes_test";
    fs::remove_all(folder);
    const auto before = memory::Ledger::instance().total();
    auto write = [&](const std::string& name, const frames::Sequence& sequence, labels::ClassList& classes, auto edit, auto made_up,
                     const std::string& scene_name) {
        datasets::nuscenes::Writer writer(folder / name, classes, &sequence, scene_name);
        labels::Resolver resolve(classes);
        for (std::size_t i = 0; i < sequence.size(); ++i) {
            const auto frame = frame_of(sequence, i);
            io::Labels labels = made_up(i, frame.table.size());
            if (labels.cls.empty()) labels = sequence.labels(i);
            const auto found = edit(i, sequence.ground_truth(i, resolve));
            writer.add(i, sequence.names()[i], frame.xyz, &frame.table, labels.cls.span(), labels.inst.span(), found,
                       sequence.poses() ? (*sequence.poses())[i] : Eigen::Matrix4d::Identity());
        }
        const auto [frames_written, annotations] = writer.finish();
        const auto& want = all["writes"][name];
        CHECK(frames_written == want["result"][0].get<std::size_t>());
        CHECK(annotations == want["result"][1].get<std::size_t>());
        CHECK(std::vector<std::string>(writer.renamed().begin(), writer.renamed().end()) == want["renamed"].get<std::vector<std::string>>());
        CHECK(writer.unmapped() == want["unmapped"].get<std::size_t>());
    };
    auto keep = [](std::size_t, std::vector<labels::Box> found) { return found; };
    auto own_labels = [](std::size_t, std::size_t) { return io::Labels{}; };
    {
        const auto sequence = datasets::open_sequence((kNs / "nuscenes").string());
        auto classes = *sequence->dataset_classes();
        write("round", *sequence, classes, keep, own_labels, "scene-x");
        same_tree(folder / "round", kNs / "round", true);  // every value is the dataset's own: the same bytes
        auto edit = [](std::size_t index, std::vector<labels::Box> found) {
            if (index != 1) return found;
            labels::Box moved = found[0];
            moved.center[0] += 1.0, moved.yaw += 0.2;
            return std::vector<labels::Box>{
                moved, box_from({{"class", 24}, {"instance", 0}, {"center", {2.0, 3.0, -1.5}}, {"size", {3.0, 3.0, 0.2}}, {"yaw", 0.5}}),
                box_from({{"class", 2}, {"instance", 9}, {"center", {-4.0, 1.0, -0.7}}, {"size", {0.7, 0.6, 1.8}}, {"yaw", -1.0}})};
        };
        write("edited", *sequence, classes, edit, own_labels, "scene-x");
        same_tree(folder / "edited", kNs / "edited", false);
    }
    {
        const auto raw = datasets::open_sequence(kRaw.string());
        labels::ClassList classes("semantickitti");
        auto extra = [](std::size_t index, std::vector<labels::Box> found) {
            const double i = static_cast<double>(index);
            found.push_back(box_from({{"class", 10}, {"instance", 0}, {"center", {1.0 + i, 2.0, -0.5}}, {"size", {4.0, 1.8, 1.5}}, {"yaw", 0.2 * i}}));
            found.push_back(box_from({{"class", 52}, {"instance", 4}, {"center", {5.0, 5.0, -0.8}}, {"size", {0.6, 0.6, 1.8}}, {"yaw", 0.0}}));
            return found;
        };
        auto made_up = [](std::size_t index, std::size_t count) {
            io::Labels out{memory::Buffer<std::uint16_t>::uninitialized(count, memory::Category::Labels),
                           memory::Buffer<std::uint32_t>::uninitialized(count, memory::Category::Labels)};
            for (std::size_t p = 0; p < count; ++p) {
                const std::uint16_t c = std::array<std::uint16_t, 6>{0, 10, 30, 40, 1, 52}[(p + index) % 6];
                out.cls[p] = c;
                out.inst[p] = static_cast<std::uint32_t>((p % 3) * (c == 10 || c == 30) + (index == 2 && p == 0 ? 1500 : 0));
            }
            return out;
        };
        std::string scene_name = raw->title();
        std::replace(scene_name.begin(), scene_name.end(), ' ', '-');
        write("other", *raw, classes, extra, made_up, scene_name);
        same_tree(folder / "other", kNs / "other", false);
    }
    CHECK(memory::Ledger::instance().total() == before);  // every buffer of the writer is given back
    // what was written reads back as a nuScenes scene
    const auto again = datasets::open_sequence((folder / "other").string());
    CHECK(again->size() == 3);
    CHECK(again->title() == "nuScenes KITTI-raw-2011_09_26_drive_0001_sync");
    if (!getenv("MAPBARBER_KEEP")) fs::remove_all(folder);
}
