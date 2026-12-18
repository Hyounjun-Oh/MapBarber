// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The voxel map editor against tests/golden/voxels: an editing and labeling session of the Python editor's own
// functions, its cursor hits, and points turned into voxels and back.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/session/voxel_editor.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;
using session::Keys;
using session::Select;
using session::VoxelEditor;

namespace {
const fs::path kGolden = MAPBARBER_GOLDEN_DIR;
const fs::path kArrays = kGolden / "voxels" / "arrays.npz";

template <typename T>
std::vector<T> array(const std::string& name) {
    const auto read = io::read_npz(kArrays, name);
    REQUIRE(io::size_of(read.type) == sizeof(T));
    std::vector<T> out(read.count());
    if (!out.empty()) std::memcpy(out.data(), read.data.data(), out.size() * sizeof(T));
    return out;
}
json expected() {
    std::ifstream in(kGolden / "voxels" / "expected.json");
    return json::parse(in);
}
view::Camera camera() {
    view::Camera out;
    out.place({3.0, -6.0, 6.5}, {3.0, 2.0, 0.6}, {0.0, 0.0, 1.0});
    return out;
}
Eigen::Vector3d point(const json& j) { return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()}; }
}  // namespace

TEST_CASE("a set of voxels is what std::set says it is") {
    std::mt19937 random(7);
    std::uniform_int_distribution<int> spot(-70, 70), far(-32768, 32767);
    maps::KeySet set;
    std::set<std::int64_t> truth;
    for (int round = 0; round < 60; ++round) {
        Keys keys;
        for (int k = 0; k < 400; ++k) keys.push_back(maps::key_of({round % 5 ? spot(random) : far(random), spot(random), round % 7 ? spot(random) / 8 : far(random)}));
        std::size_t changed = 0;
        if (round % 3) for (const auto key : keys) changed += truth.insert(key).second;
        else for (const auto key : keys) changed += truth.erase(key);
        CHECK((round % 3 ? set.add(keys) : set.remove(keys)) == changed);
        CHECK(set.size() == truth.size());
    }
    CHECK(set.keys() == Keys(truth.begin(), truth.end()));
    const auto [low, high] = *set.bounds();
    CHECK((low[0] >= -32768 && high[0] <= 32767 && low[0] < -1000));
    CHECK(maps::cell_of(maps::key_of({-32768, 5, 32767})) == maps::Cell{-32768, 5, 32767});
    CHECK(algo::pack(-3, 70, 12) == maps::key_of({-3, 70, 12}));
    for (const auto key : truth) REQUIRE(set.contains(key));
    set.clear();
    CHECK((set.empty() && !set.bounds() && set.bytes() == 0));
}

TEST_CASE("a session in the voxel editor gives the Python editor's state after every step, back and forth, and its files") {
    const auto held = memory::Ledger::instance().total();
    const fs::path folder = fs::temp_directory_path() / "mapbarber_voxel_session";
    fs::remove_all(folder), fs::create_directories(folder);
    fs::copy(kGolden / "voxels" / "room.bt", folder / "room.bt");
    {
        const json all = expected();
        const auto document = VoxelEditor::open(folder / "room.bt");
        VoxelEditor& editor = *document;
        CHECK(editor.resolution() == 0.05);
        CHECK_FALSE(editor.dirty());
        const auto eye = camera();
        const Keys original = editor.voxels().keys();
        std::set<std::int64_t> cells(original.begin(), original.end());
        for (std::size_t number = 0; number < all["steps"].size(); ++number) {
            const auto& want = all["steps"][number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>(), mine = std::to_string(number);
            INFO("step " << number << ": " << what << " " << how.dump());
            const auto ray = [&] { return eye.ray(how["x"].get<double>(), how["y"].get<double>(), 1000, 700); };
            if (what == "click") {
                const std::string tool = how["tool"].get<std::string>();
                const bool ctrl = how["ctrl"].get<bool>();
                const Keys keys = editor.target(ray(), how["brush"].get<int>(), tool == "add", how["plane"].get<double>());
                if (tool == "select") editor.select(keys, ctrl ? Select::Remove : Select::Add);
                else if (tool == "add") editor.edit(keys, {});
                else if (tool == "delete") editor.edit({}, keys);
                else editor.label(keys, ctrl ? std::uint16_t{0} : how["brush"] == 9 ? std::uint16_t{3} : std::uint16_t{5});
            } else if (what == "selection_back") {
                CHECK(editor.selection_back());
            } else if (what == "rectangle") {
                editor.clear_selection();
                editor.select(editor.in_rectangle(eye, 1000, 700, {how["a"][0].get<double>(), how["a"][1].get<double>()}, {how["b"][0].get<double>(), how["b"][1].get<double>()}, how["front"].get<bool>()), Select::Add);
            } else if (what == "delete_selection") {
                editor.delete_selection();
            } else if (what == "undo") {
                CHECK(editor.undo());
            } else if (what == "redo") {
                CHECK(editor.redo());
            } else if (what == "slice" || what == "range") {
                session::VoxelClip clip;
                clip.sliced = how["on"].get<bool>(), clip.axis = how["axis"].get<int>(), clip.position = how["at"].get<double>(), clip.below = how["keep"] == "below";
                clip.tilt = {how["tilt"][0].get<double>(), how["tilt"][1].get<double>()}, clip.centre = point(how["centre"]);
                if (what == "range") clip.low = point(how["low"]), clip.high = point(how["high"]);
                editor.set_clip(clip);
            } else if (what == "select_all") {
                editor.select_all();
            } else if (what == "invert") {
                editor.invert_selection();
            } else if (what == "box_select") {
                editor.select(editor.in_box(point(how["low"]), point(how["high"])), Select::Add);
            } else if (what == "box_fill") {
                editor.fill_box(point(how["low"]), point(how["high"]));
            } else if (what == "box_delete") {
                editor.edit({}, editor.in_box(point(how["low"]), point(how["high"])));
            } else if (what == "islands") {
                const auto [keys, count] = editor.islands(how["size"].get<std::size_t>());
                CHECK(count == how["count"].get<std::size_t>());
                editor.select(keys, Select::Replace);
            } else if (what == "label_mode") {
                editor.labeling = true, editor.clear_selection();
            } else if (what == "protect") {
                editor.protect = how["on"].get<bool>();
            } else if (what == "label_selection") {
                editor.label_selection(how["number"].get<std::uint16_t>());
            } else if (what == "smart") {
                editor.clear_selection();
                const auto hit = editor.pick(ray());
                REQUIRE(hit);
                CHECK(maps::cell_of(hit->key) == how["hit"].get<maps::Cell>());
                session::VoxelSmart options;
                options.mode = how["mode"] == "object" ? session::Smart::Object : how["mode"] == "plane" ? session::Smart::Plane : session::Smart::Surface;
                options.stop_bends = how["bends"].get<bool>(), options.flatness = how["flatness"].get<double>();
                editor.select(editor.smart(hit->key, options).keys, Select::Add);
            } else if (what == "select_class") {
                editor.select(editor.with_class(how["number"].get<std::uint16_t>()), Select::Replace, true);
            } else {
                REQUIRE(what == "start");
            }
            for (const auto key : array<std::int64_t>(mine + ".added")) cells.insert(key);
            for (const auto key : array<std::int64_t>(mine + ".removed")) cells.erase(key);
            const bool same_cells = editor.voxels().keys() == Keys(cells.begin(), cells.end());
            CHECK(same_cells);
            const auto selected = array<std::int64_t>(mine + ".selected");
            const Keys now = editor.selected().keys();
            CHECK(now.size() == selected.size());
            const bool same_selection = now == selected;
            CHECK(same_selection);
            const auto labeled = array<std::int64_t>(mine + ".labeled");
            const auto cls = array<std::uint16_t>(mine + ".cls");
            std::size_t wrong = 0, mine_labeled = 0;
            for (std::size_t k = 0; k < labeled.size(); ++k) wrong += editor.labels().get(labeled[k]) != cls[k];
            for (const auto key : editor.voxels().keys()) mine_labeled += editor.labels().get(key) != 0;
            CHECK(wrong == 0);
            CHECK(mine_labeled == labeled.size());
            CHECK(editor.changes().added == want["changes"][0].get<std::size_t>());
            CHECK(editor.changes().removed == want["changes"][1].get<std::size_t>());
            CHECK(editor.visible_count() == want["visible"].get<std::size_t>());
        }
        for (const auto& [at, want] : all["picks"].items()) {
            INFO("pixel " << at);
            const auto comma = at.find(',');
            const auto hit = editor.pick(eye.ray(std::stod(at.substr(0, comma)), std::stod(at.substr(comma + 1)), 1000, 700));
            REQUIRE(hit.has_value() == !want.is_null());
            if (!hit) continue;
            CHECK(maps::cell_of(hit->key) == maps::Cell{want[0].get<int>(), want[1].get<int>(), want[2].get<int>()});
            CHECK((hit->axis == want[3].get<int>() && hit->sign == want[4].get<int>()));
        }
        // saved and read again: the same voxels and labels, in all three formats
        CHECK(editor.dirty());
        const Keys final = editor.voxels().keys();
        for (const char* name : {"again.bt", "again.ot", "again.npz"}) {
            INFO(name);
            editor.save(folder / name);
            CHECK_FALSE(editor.dirty());
            const auto again = VoxelEditor::open(folder / name);
            CHECK(again->resolution() == editor.resolution());
            const bool same = again->voxels().keys() == final;
            CHECK(same);
            std::size_t wrong = 0;
            for (const auto key : final) wrong += again->labels().get(key) != editor.labels().get(key);
            CHECK(wrong == 0);
            CHECK(again->classes().dumps() == editor.classes().dumps());
        }
        // all the way back: what was read
        std::size_t steps = 0;
        while (editor.undo()) ++steps;
        CHECK(steps > 8);
        const bool back = editor.voxels().keys() == original;
        CHECK(back);
        CHECK_FALSE(editor.labels().any());
        while (editor.redo()) {}
        const bool forth = editor.voxels().keys() == final;
        CHECK(forth);
        CHECK_FALSE(editor.dirty());
        // labels taken away do not come back from the file beside the map
        editor.protect = false;
        editor.label(final, 0);
        editor.save(folder / "again.bt");
        CHECK_FALSE(VoxelEditor::open(folder / "again.bt")->labels().any());
        // centres as points, with their classes
        CHECK(editor.undo());
        editor.write(folder / "centres.pcd");
        const auto cloud = io::read_cloud(folder / "centres.pcd");
        CHECK(cloud.size() == final.size());
        CHECK(cloud.has("label"));
    }
    fs::remove_all(folder);
    CHECK(memory::Ledger::instance().total() == held);
}

TEST_CASE("strokes are one step, and the journal keeps within its limit") {
    const auto document = VoxelEditor::open(kGolden / "voxels" / "room.bt");
    VoxelEditor& editor = *document;
    const Keys keys = editor.voxels().keys();
    const std::span<const std::int64_t> all(keys);
    {
        const VoxelEditor::Step stroke(editor);
        for (std::size_t k = 0; k < 10; ++k) editor.edit({}, all.subspan(100 * k, 100));
        for (std::size_t k = 20; k < 30; ++k) editor.select(all.subspan(100 * k, 100), Select::Add);
        for (std::size_t k = 40; k < 50; ++k) editor.label(all.subspan(100 * k, 120), static_cast<std::uint16_t>(k % 3 + 1));
    }
    CHECK(editor.selected().size() == 1000);
    CHECK(editor.voxels().size() == keys.size() - 1000);
    CHECK(editor.selection_back());
    CHECK(editor.selected().empty());
    CHECK(editor.undo());
    CHECK_FALSE(editor.can_undo());
    CHECK(editor.voxels().size() == keys.size());
    CHECK_FALSE(editor.labels().any());
    CHECK_FALSE(editor.dirty());
    CHECK(editor.redo());
    CHECK(editor.labels().get(keys[4005]) == 2);
    CHECK(editor.undo());
    editor.set_undo_limit(5000);
    for (std::size_t k = 0; k < 10; ++k) editor.edit({}, all.subspan(300 * k, 300));
    CHECK(memory::Ledger::instance().used(memory::Category::Undo) <= 5000);
    std::size_t steps = 0;
    while (editor.undo()) ++steps;
    CHECK(steps == 2);
    CHECK_THROWS(editor.edit_classes());
    CHECK_THROWS(editor.fill_box({-1000, -1000, -1000}, {1000, 1000, 1000}));
}

TEST_CASE("only sides that can be seen are drawn, also next to another chunk and at a cut") {
    Keys block;
    for (int x = 60; x < 68; ++x)
        for (int y = 0; y < 8; ++y)
            for (int z = 0; z < 8; ++z) block.push_back(maps::key_of({x, y, z}));
    VoxelEditor editor(block, 0.1);
    const auto sides = [&] {
        std::size_t out = 0;
        for (const auto id : editor.voxels().chunks()) out += editor.faces(id).size();
        return out;
    };
    CHECK(editor.voxels().chunks().size() == 2);
    CHECK(sides() == 6 * 64);
    session::VoxelClip clip;
    clip.sliced = true, clip.axis = 2, clip.position = 0.4;
    editor.set_clip(clip);
    CHECK(sides() == 2 * 64 + 4 * 32);  // the cut is closed
    editor.set_clip({});
    editor.take_changes();
    const std::int64_t hole[1] = {maps::key_of({63, 4, 4})};  // at the border of both chunks
    editor.edit({}, hole);
    CHECK(editor.take_changes().chunks.size() == 2);
    CHECK(sides() == 6 * 64 + 6);
    editor.undo();
    const std::int64_t one[1] = {maps::key_of({60, 0, 0})};
    editor.select(one, Select::Add), editor.label(one, 4);
    std::size_t marked = 0;
    for (const auto& face : editor.faces(editor.voxels().chunks().front())) marked += face.word == (4u | 1u << 16);
    CHECK(marked == 3);
}

TEST_CASE("points become voxels by vote, and come back with only the labels a person changed") {
    const json want = expected()["convert"];
    const double size = want["size"].get<double>();
    const fs::path street = kGolden / "tracking" / "street";
    const auto table = io::read_cloud(street / "velodyne" / "000000.bin");
    std::vector<double> xyz;
    for (std::size_t p = 0; p < table.size(); ++p)
        for (int a = 0; a < 3; ++a) xyz.push_back(table.coordinate(p, a));
    const auto cls = array<std::uint16_t>("cloud.cls");
    const auto object = array<std::uint32_t>("cloud.inst");
    session::VoxelBuilder builder(size, labels::ClassList::load(street / "labels.yaml"), {2});
    for (std::size_t from = 0; from < cls.size(); from += 1000) {  // in pieces, as frames come
        const std::size_t many = std::min<std::size_t>(1000, cls.size() - from);
        builder.add(std::span(xyz).subspan(3 * from, 3 * many), std::span(cls).subspan(from, many));
    }
    const auto map = builder.finish();
    const auto keys = array<std::int64_t>("vote.keys");
    const auto winner = array<std::uint16_t>("vote.cls");
    REQUIRE(map->voxels().keys() == keys);
    std::size_t wrong = 0;
    for (std::size_t k = 0; k < keys.size(); ++k) wrong += map->labels().get(keys[k]) != winner[k];
    CHECK(wrong == 0);
    const std::int64_t fresh[2] = {maps::key_of({2, 3, 20}), maps::key_of({2, 3, 21})};
    const auto changed = array<std::int64_t>("map.changed");  // some of them not in the map any more: labels outlive their voxels
    map->label(changed, 6);
    map->edit(fresh, array<std::int64_t>("map.gone"));
    CHECK(map->mixed(0.9) == array<std::int64_t>("mixed"));
    const auto back = session::restore_points(xyz, cls, object, *map, {2});
    CHECK(back.relabeled == want["relabeled"].get<std::size_t>());
    CHECK(back.relabeled_voxels == want["relabeled_voxels"].get<std::size_t>());
    CHECK(back.dropped == want["dropped"].get<std::size_t>());
    CHECK(back.fresh.size() == 3 * want["added"].get<std::size_t>());
    const bool same_cls = back.cls == array<std::uint16_t>("back.cls"), same_object = back.object == array<std::uint32_t>("back.inst");
    CHECK(same_cls);
    CHECK(same_object);
    std::vector<double> places;
    back.kept.for_each([&](std::size_t p) { places.insert(places.end(), xyz.begin() + static_cast<std::ptrdiff_t>(3 * p), xyz.begin() + static_cast<std::ptrdiff_t>(3 * p + 3)); });
    places.insert(places.end(), back.fresh.begin(), back.fresh.end());
    const bool same_places = places == array<double>("back.xyz");
    CHECK(same_places);
}
