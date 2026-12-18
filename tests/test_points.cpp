// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Editing the points of a single cloud against tests/golden/points: deleting, noise filters, thinning, ground, box and
// slice of the Python editor's own functions, and the files it saves.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/session/label_editor.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;
using session::LabelEditor;
using session::Select;

namespace {
const fs::path kPoints = fs::path(MAPBARBER_GOLDEN_DIR) / "points";
using Ids = std::vector<std::uint32_t>;

Ids array(const std::string& name) {
    const auto read = io::read_npz(kPoints / "arrays.npz", name);
    Ids out(read.count());
    for (std::size_t k = 0; k < out.size(); ++k) out[k] = static_cast<std::uint32_t>(read.value(k));
    return out;
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
Eigen::Vector3d point(const json& j) { return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()}; }
Ids ids_of(const session::Points& points) { return points.empty() ? Ids{} : points[0].ids; }
fs::path fresh_folder(const char* name) {
    const fs::path out = fs::temp_directory_path() / name;
    fs::remove_all(out), fs::create_directories(out);
    fs::copy(kPoints / "cloud.pcd", out / "cloud.pcd");
    return out;
}
Ids removed_of(const session::Frame& frame) {
    Ids out;
    if (frame.removed.size()) frame.removed.for_each([&](std::size_t p) { out.push_back(static_cast<std::uint32_t>(p)); });
    return out;
}
}  // namespace

TEST_CASE("points are deleted, filtered and cut as in the Python editor, and what is left is saved as it saves it") {
    const auto held = memory::Ledger::instance().total();
    const fs::path folder = fresh_folder("mapbarber_points_session");
    {
        std::ifstream in(kPoints / "expected.json");
        const json all = json::parse(in);
        const auto document = session::Document::open((folder / "cloud.pcd").string());
        LabelEditor editor(*document);
        editor.labeling = false;
        editor.show({0});
        auto& frame = document->frame(0);
        CHECK(frame.size() == all["points"].get<std::size_t>());
        std::set<std::uint32_t> gone;
        view::Camera eye;
        eye.place({2.0, -14.0, 9.0}, {9.0, 1.0, 0.0}, {0, 0, 1});
        std::size_t clipped_selection = 0;
        for (std::size_t number = 0; number < all["steps"].size(); ++number) {
            const auto& want = all["steps"][number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << what << " " << how.dump());
            const auto near = [&] { return editor.within(point(how["centre"]), how["radius"].get<double>()); };
            if (what == "select") editor.select(near(), how["how"] == "add" ? Select::Add : Select::Remove);
            else if (what == "delete") editor.remove(near());
            else if (what == "delete_selection") editor.remove(editor.selection());
            else if (what == "undo") CHECK(editor.undo());
            else if (what == "redo") CHECK(editor.redo());
            else if (what == "outliers") editor.select(editor.outliers(how["neighbours"].get<std::size_t>(), how["ratio"].get<double>()), Select::Replace);
            else if (what == "sparse") editor.select(editor.sparse(how["radius"].get<double>(), how["minimum"].get<std::size_t>()), Select::Replace);
            else if (what == "thin_out") editor.remove(editor.surplus(how["leaf"].get<double>()));
            else if (what == "ground") {
                algo::GroundSettings settings;
                settings.cell = how["cell"].get<double>(), settings.slope = how["slope"].get<double>(), settings.tolerance = how["tolerance"].get<double>();
                editor.select(editor.ground(settings, how["wanted"].get<bool>()), Select::Replace);
            } else if (what == "rectangle") {
                editor.clear_selection();
                editor.select(editor.in_rectangle(eye, 1000, 700, {how["a"][0].get<double>(), how["a"][1].get<double>()}, {how["b"][0].get<double>(), how["b"][1].get<double>()}, how["front"].get<bool>(), how["tolerance"].get<double>()), Select::Add);
            } else if (what == "clip") {
                session::Clip clip;
                clip.sliced = how["on"].get<bool>(), clip.axis = how["axis"].get<int>(), clip.position = how["at"].get<double>(), clip.below = how["keep"] == "below";
                clip.tilt = {how["tilt"][0].get<double>(), how["tilt"][1].get<double>()}, clip.centre = point(how["centre"]);
                if (how.contains("low")) clip.low = point(how["low"]), clip.high = point(how["high"]);
                editor.set_clip(clip);
            } else if (what == "select_all") editor.select_all();
            else if (what == "invert") editor.invert_selection();
            else if (what == "box_select") editor.select(editor.inside(point(how["low"]), point(how["high"])), Select::Add);
            else if (what == "box_delete") editor.remove(editor.inside(point(how["low"]), point(how["high"])));
            else if (what == "box_delete_outside") editor.remove(editor.inside(point(how["low"]), point(how["high"]), false));
            else REQUIRE(what == "start");
            for (const auto p : array(std::to_string(number) + ".removed")) gone.insert(p);
            for (const auto p : array(std::to_string(number) + ".back")) gone.erase(p);
            const bool same_removed = removed_of(frame) == Ids(gone.begin(), gone.end());
            CHECK(same_removed);
            Ids selected = array(std::to_string(number) + ".selected");
            if (what == "clip") {  // hidden points leave the selection; the golden comes from functions below the window, where that happens
                clipped_selection += selected.size();
                std::erase_if(selected, [&](std::uint32_t p) { return !editor.visible(frame, p); });
                clipped_selection -= selected.size();
            }
            CHECK(ids_of(editor.selection()) == selected);
            CHECK(editor.selected() == selected.size());
            CHECK(editor.removed() == want["unsaved"].get<std::size_t>());
            CHECK(session::count(editor.all()) == want["visible"].get<std::size_t>());
        }
        CHECK(clipped_selection > 0);
        for (const auto& [name, points] : all["files"].items()) {
            INFO(name);
            editor.save_as(folder / name);
            CHECK(editor.points_left() == points.get<std::size_t>());
            const bool same = bytes_of(folder / name) == bytes_of(kPoints / "saved" / name);
            CHECK(same);
            for (const char* suffix : {".labels.npz", ".labels.yaml"}) {
                REQUIRE(fs::exists(folder / (name + suffix)) == fs::exists(kPoints / "saved" / (name + suffix)));
                if (fs::exists(folder / (name + suffix)) && std::string(suffix) == ".labels.yaml") CHECK(bytes_of(folder / (name + suffix)) == bytes_of(kPoints / "saved" / (name + suffix)));
            }
            CHECK_FALSE(editor.dirty());
            CHECK(editor.removed() == 0);
            CHECK(document->title() == name);
        }
        // back to all points, through files of every kind: no field was lost on the way
        while (editor.undo()) {}
        CHECK(removed_of(frame).empty());
        CHECK(editor.dirty());
        editor.save_as(folder / "whole.pcd");
        const auto whole = io::read_cloud(folder / "whole.pcd"), first = io::read_cloud(kPoints / "cloud.pcd");
        REQUIRE(whole.size() == editor.points_left());
        std::size_t wrong = 0, at = 0;
        for (std::size_t p = 0; p < first.size(); ++p) {
            if (!frame.local(p).allFinite()) continue;
            for (const auto& field : first.fields()) wrong += whole.get(at, *whole.find(field.name)) != first.get(p, field);
            ++at;
        }
        CHECK(wrong == 0);
    }
    fs::remove_all(folder);
    CHECK(memory::Ledger::instance().total() == held);
}

TEST_CASE("saving over the file that was opened keeps undo alive, and a damaged or foreign file is never written over") {
    for (const char* name : {"cloud.pcd", "cloud.ply", "cloud.xyz", "cloud.bin"}) {
        INFO(name);
        const fs::path folder = fresh_folder("mapbarber_points_saving");
        io::save_cloud(folder / name, io::read_cloud(kPoints / "cloud.pcd").take([] { Ids ids(3000); for (std::uint32_t k = 0; k < 3000; ++k) ids[k] = k; return ids; }()));
        const std::string original = bytes_of(folder / name);
        const auto document = session::Document::open((folder / name).string());
        LabelEditor editor(*document);
        editor.labeling = false;
        editor.show({0});
        editor.rule = session::Rule::All;
        const auto some = editor.surplus(0.5);
        const std::size_t many = editor.remove(some);
        REQUIRE(many > 100);
        CHECK(editor.remove(some) == 0);  // gone already
        CHECK(editor.within({document->frame(0).world(some[0].ids[0])}, 1e-6).empty());
        CHECK(editor.dirty());
        editor.save();
        CHECK_FALSE(editor.dirty());
        CHECK(io::read_cloud(folder / name).size() == 3000 - many);
        CHECK(session::Document::open((folder / name).string())->frame(0).size() == 3000 - many);
        auto first = editor.all();
        first[0].ids.resize(50);
        CHECK(editor.label(first, 5).changed > 0);  // labels alone, on top of a smaller file
        editor.save();
        CHECK_FALSE(editor.dirty());
        CHECK(editor.undo());
        CHECK(editor.undo());
        CHECK(editor.dirty());
        CHECK(editor.removed() == 0);
        editor.save();
        const auto again = io::read_cloud(folder / name);
        REQUIRE(again.size() == 3000);
        if (std::string(name) == "cloud.pcd" || std::string(name) == "cloud.bin") {
            const bool same = bytes_of(folder / name) == original;
            CHECK(same);
        }
        // changed by somebody else meanwhile: said, not written over
        editor.remove(some);
        editor.save();
        std::ofstream(folder / name, std::ios::binary | std::ios::trunc) << original.substr(0, original.size() / 2);
        const std::string foreign = bytes_of(folder / name);
        editor.undo();
        if (std::string(name) == "cloud.pcd" || std::string(name) == "cloud.ply") {
            CHECK_THROWS(editor.save());
            const bool untouched = bytes_of(folder / name) == foreign;
            CHECK(untouched);
            CHECK(editor.dirty());
        }
        fs::remove_all(folder);
    }
}

TEST_CASE("deleted points are not labeled, boxed, counted or exported, and survive a crash as deleted") {
    const fs::path folder = fresh_folder("mapbarber_points_labels"), copy = folder / "recovery" / "copy";
    const auto document = session::Document::open((folder / "cloud.pcd").string());
    LabelEditor editor(*document);
    editor.show({0});
    auto& frame = document->frame(0);
    const std::size_t cars = session::count(editor.with_class(4));
    REQUIRE(cars > 20);
    const std::size_t gone = editor.remove(editor.within({10.0, 3.0, 0.8}, 1.5));
    REQUIRE(gone > 10);
    CHECK(session::count(editor.with_class(4)) < cars);
    editor.rule = session::Rule::All;
    CHECK(editor.assign(editor.all(), std::uint16_t{6}, std::nullopt, true) == editor.points_left());
    CHECK(editor.suggestions() == editor.points_left());
    const auto done = editor.export_to(folder / "out", {}, 0.6);
    CHECK(done.points_left_out == editor.points_left());
    CHECK(fs::file_size(folder / "out" / "velodyne" / "000000.bin") == 16 * editor.points_left());
    editor.write_copy(copy);
    const auto again = session::Document::open((folder / "cloud.pcd").string());
    LabelEditor other(*again);
    other.show({0});
    CHECK(other.restore_copy(copy) == 1);
    CHECK(removed_of(again->frame(0)) == removed_of(frame));
    CHECK(other.dirty());
    CHECK(other.undo());
    CHECK(removed_of(again->frame(0)).empty());
    // frames of a sequence are never changed
    const auto street = session::Document::open((fs::path(MAPBARBER_GOLDEN_DIR) / "tracking" / "street").string());
    LabelEditor frames(*street);
    frames.show({0});
    CHECK_THROWS(frames.remove(frames.all()));
    CHECK_THROWS(frames.save_as(folder / "street.pcd"));
    fs::remove_all(folder);
}
