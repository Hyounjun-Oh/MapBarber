// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Labeling by hand against tests/golden/editing: the Python editor's own functions, called one after the other on the
// demo street. After every step the selection, all labels, suggestions and boxes must be the same.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <nlohmann/json.hpp>

#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/labels/box_io.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/session/commands.hpp"
#include "mapbarber/session/label_editor.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;
using session::LabelEditor;
using session::Rule;
using session::Select;

namespace {
const fs::path kGolden = MAPBARBER_GOLDEN_DIR;

// The Python editor turns frames into world coordinates and back, by rotations written with nine digits.
constexpr double kRoundTrip = 1e-7;

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

fs::path copy_of_street(const char* name) {
    const fs::path out = fs::temp_directory_path() / name;
    fs::remove_all(out);
    fs::copy(kGolden / "tracking" / "street", out, fs::copy_options::recursive);
    return out;
}

Eigen::Vector3d point(const json& j) { return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()}; }

struct State {  // what the Python editor holds, per frame shown
    std::map<std::size_t, std::vector<std::uint32_t>> words;
    std::map<std::size_t, std::vector<bool>> pending;
};

void same(LabelEditor& editor, const State& state, const json& want) {
    for (const auto index : editor.shown()) {
        INFO("frame " << index);
        const auto& frame = editor.document().frame(index);
        std::vector<std::uint32_t> selected;
        std::size_t wrong = 0;
        for (std::size_t p = 0; p < frame.size(); ++p) {
            if (frame.chosen(p)) selected.push_back(static_cast<std::uint32_t>(p));
            wrong += static_cast<std::size_t>((frame.labels.empty() ? 0u : frame.labels[p]) != state.words.at(index)[p] || frame.suggested(p) != state.pending.at(index)[p]);
        }
        CHECK(wrong == 0);
        const std::string key = std::to_string(index);
        CHECK(selected == want["selected"][key].get<std::vector<std::uint32_t>>());
        const auto& boxes = want["boxes"][key];
        REQUIRE(frame.boxes.size() == boxes.size());
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            INFO("box " << b);
            const auto& mine = frame.boxes[b];
            CHECK(mine.cls == boxes[b]["class"].get<int>());
            CHECK(mine.instance == boxes[b].value("instance", 0u));
            for (std::size_t a = 0; a < 3; ++a) {
                CHECK(std::abs(mine.center[a] - boxes[b]["center"][a].get<double>()) < kRoundTrip);
                CHECK(std::abs(mine.size[a] - boxes[b]["size"][a].get<double>()) < kRoundTrip);
            }
            CHECK(std::abs(mine.yaw - boxes[b]["yaw"].get<double>()) < kRoundTrip);
            for (const char* field : {"points", "key", "accepted"}) {
                CHECK(mine.extra.contains(field) == boxes[b].contains(field));
                if (boxes[b].contains(field)) CHECK(json(mine.extra.value(field, nlohmann::ordered_json())) == boxes[b][field]);
            }
        }
    }
}
}  // namespace

TEST_CASE("a labeling session gives the Python editor's state after every step, back and forth, and its files") {
    const auto before = memory::Ledger::instance().total();
    const fs::path folder = copy_of_street("mapbarber_editing_test");
    for (const char* name : {"labels/000005.label", "labels/000015.label", "boxes/000005.json", "boxes/000015.json"}) fs::remove(folder / name);
    {
        std::ifstream in(kGolden / "editing" / "expected.json");
        const json steps = json::parse(in);
        const auto document = session::Document::open(folder.string());
        LabelEditor editor(*document);
        editor.show({0, 1, 2, 3});
        CHECK_FALSE(editor.dirty());
        State state;
        for (const auto index : editor.shown()) {
            const auto& frame = document->frame(index);
            state.words[index] = frame.labels.empty() ? std::vector<std::uint32_t>(frame.size()) : std::vector<std::uint32_t>(frame.labels.begin(), frame.labels.end());
            state.pending[index].assign(frame.size(), false);
        }
        const State start = state;
        std::size_t undoable = 0;
        for (std::size_t number = 0; number < steps.size(); ++number) {
            const auto& want = steps[number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << what << " " << how.dump());
            if (how.contains("rule")) editor.rule = how["rule"] == "all" ? Rule::All : how["rule"] == "only" ? Rule::Only : Rule::Unlabeled;
            if (how.contains("rule_class")) editor.rule_class = how["rule_class"].get<std::uint16_t>();
            if (how.contains("locked")) editor.locked = how["locked"].get<std::set<std::uint16_t>>();
            if (how.contains("hidden")) editor.hidden = how["hidden"].get<std::set<std::uint16_t>>();
            session::BoxOptions boxes;
            boxes.min_points = how.value("min_points", std::size_t{20});
            const auto near = [&] { return editor.within(point(how["centre"]), how["radius"].get<double>()); };
            const auto unlabeled = [&] {
                const Rule kept = std::exchange(editor.rule, Rule::Unlabeled);
                auto out = editor.writable(near());
                editor.rule = kept;
                return out;
            };
            if (what == "select") {
                editor.select(near(), how["how"] == "add" ? Select::Add : how["how"] == "remove" ? Select::Remove : Select::Replace);
            } else if (what == "clear_some") {
                auto some = editor.with_class(how["cls"].get<std::uint16_t>());
                some.resize(1), some[0].ids.resize(how["first"].get<std::size_t>());
                editor.assign(some, std::uint16_t{0}, 0u);
            } else if (what == "selection_back") {
                CHECK(editor.selection_back());
            } else if (what == "rectangle") {
                view::Camera camera;
                camera.place(point(how["eye"]), point(how["focus"]), point(how["up"]));
                const auto corner = [&](const char* name) { return Eigen::Vector2d(how[name][0].get<double>(), how[name][1].get<double>()); };
                editor.select(editor.in_rectangle(camera, how["width"].get<double>(), how["height"].get<double>(), corner("a"), corner("b"), how["front"].get<bool>()), Select::Replace);
            } else if (what == "label_selection") {
                editor.label_selection(how["number"].get<std::uint16_t>());
            } else if (what == "label") {
                editor.label(near(), how["number"].get<std::uint16_t>());
            } else if (what == "smart") {
                session::SmartOptions options;
                options.mode = how["mode"] == "object" ? session::Smart::Object : how["mode"] == "plane" ? session::Smart::Plane : session::Smart::Surface;
                options.gap = how["gap"].get<double>();
                options.bend = how.contains("bend") ? std::optional<double>(how["bend"].get<double>()) : std::nullopt;
                const auto found = editor.smart(point(how["point"]), options);
                editor.select(found.points, Select::Replace);
            } else if (what == "boxes_for_class") {
                editor.boxes_for_class(how["number"].get<std::uint16_t>(), boxes);
            } else if (what == "split_objects") {
                editor.split_objects(how["number"].get<std::uint16_t>(), boxes);
            } else if (what == "box_from_selection") {
                const auto made = editor.box_from_selection(boxes);
                REQUIRE(made);
                CHECK(made->first == 3);
            } else if (what == "boxes_for_objects") {
                editor.boxes_for_objects(boxes);
            } else if (what == "refit") {
                CHECK(editor.refit(how["frame"].get<std::size_t>(), how["box"].get<std::size_t>(), boxes));
            } else if (what == "delete_box") {
                editor.delete_box(how["frame"].get<std::size_t>(), how["box"].get<std::size_t>());
            } else if (what == "dissolve") {
                editor.dissolve(editor.with_object(how["object"].get<std::uint32_t>()));
            } else if (what == "merge") {
                editor.merge_selection();
            } else if (what == "suggest") {
                editor.assign(unlabeled(), how["number"].get<std::uint16_t>(), std::nullopt, true);
            } else if (what == "accept") {
                CHECK(editor.suggestions() > 0);
                CHECK(editor.accept(how["score"].get<double>()) > 0);
                CHECK(editor.suggestions() == 0);
            } else if (what == "reject") {
                editor.reject();
            } else if (what == "next_unlabeled") {
                editor.select(editor.next_unlabeled(how["gap"].get<double>()), Select::Replace);
            } else {
                REQUIRE(what == "start");
            }
            std::size_t next = 0;
            for (const auto& [key, ids] : want["changed"].items())
                for (const auto& id : ids) {
                    const auto frame = std::stoul(key), p = id.get<std::size_t>();
                    state.words[frame][p] = want["cls"][next].get<std::uint32_t>() | (want["inst"][next].get<std::uint32_t>() << 16);
                    state.pending[frame][p] = want["pending"][next].get<bool>(), ++next;
                }
            same(editor, state, want);
        }
        // all the way back, and all the way forward again
        CHECK(editor.dirty());
        while (editor.undo()) ++undoable;
        CHECK(undoable > 12);
        editor.clear_selection();
        json first = steps[0];
        same(editor, start, first);
        CHECK_FALSE(editor.dirty());
        std::size_t again = 0;
        while (editor.redo()) ++again;
        CHECK(again == undoable);
        json last = steps.back();
        for (auto& [_, ids] : last["selected"].items()) ids = json::array();
        same(editor, state, last);
        // saved as the Python editor saves
        CHECK(editor.dirty_frames() == std::set<std::size_t>{0, 1, 2, 3});
        editor.save();
        CHECK_FALSE(editor.dirty());
        for (const char* name : {"000000", "000001", "000002", "000003"}) {
            INFO(name);
            CHECK(bytes_of(folder / "labels" / (std::string(name) + ".label")) == bytes_of(kGolden / "editing" / "saved" / "labels" / (std::string(name) + ".label")));
            const auto mine = json::parse(bytes_of(folder / "boxes" / (std::string(name) + ".json"))), theirs = json::parse(bytes_of(kGolden / "editing" / "saved" / "boxes" / (std::string(name) + ".json")));
            CHECK(mine["frame"] == theirs["frame"]);
            CHECK(mine["boxes"].size() == theirs["boxes"].size());
        }
        CHECK(bytes_of(folder / "labels.yaml") == bytes_of(kGolden / "editing" / "saved" / "labels.yaml"));
        CHECK(editor.undo());  // past a save, the document is changed again
        CHECK(editor.dirty());
        CHECK(editor.redo());
        CHECK_FALSE(editor.dirty());
    }
    fs::remove_all(folder);
    CHECK(memory::Ledger::instance().total() == before);
}

TEST_CASE("unsaved labels survive in a copy") {
    const fs::path folder = copy_of_street("mapbarber_recovery_test"), copy = fs::temp_directory_path() / "mapbarber_recovery_copy";
    fs::remove_all(copy);
    std::vector<std::uint32_t> words;
    {
        const auto document = session::Document::open(folder.string());
        LabelEditor editor(*document);
        editor.show({0, 1, 2});
        editor.rule = Rule::All;
        editor.label(editor.within({10.0, 3.0, 0.8}, 3.0), 6, true);
        session::BoxOptions options;
        options.min_points = 8;
        CHECK(editor.boxes_for_class(6, options).boxes > 0);
        editor.write_copy(copy);
        editor.write_copy(copy);  // again over the first
        CHECK(editor.dirty());
        // it replaces copies of its own only, never some other folder
        CHECK_THROWS(editor.write_copy(""));
        CHECK_THROWS(editor.write_copy("."));
        CHECK_THROWS(editor.write_copy(folder / "velodyne"));
        CHECK(fs::exists(folder / "velodyne" / "000000.bin"));
        words.assign(document->frame(1).labels.begin(), document->frame(1).labels.end());
    }  // "crashed": nothing was saved
    const auto document = session::Document::open(folder.string());
    LabelEditor editor(*document);
    editor.show({0});
    CHECK(document->frame(1).labels.empty());
    CHECK(editor.restore_copy(copy) == 3);
    CHECK(std::vector<std::uint32_t>(document->frame(1).labels.begin(), document->frame(1).labels.end()) == words);
    CHECK_FALSE(document->frame(1).boxes.empty());
    CHECK(editor.dirty());
    CHECK(editor.undo());
    CHECK_FALSE(editor.can_undo());
    CHECK(document->frame(1).boxes.empty());
    CHECK(fs::exists(copy / "labels.yaml"));
    fs::remove_all(copy), fs::remove_all(folder);
}

TEST_CASE("object numbers are new in the whole sequence, shown or not") {
    const fs::path folder = copy_of_street("mapbarber_numbers_test");
    const auto document = session::Document::open(folder.string());
    LabelEditor editor(*document);
    editor.show({15});  // holds objects 4 and 5; frame 0, not shown, holds 1 to 3
    std::uint32_t top = 0;
    const auto other = session::Document::open(folder.string());
    for (const std::size_t index : {0, 5, 15})
        for (const auto& box : other->frame(index).boxes) top = std::max(top, box.instance);
    CHECK(editor.next_object() == top + 1);
    editor.rule = Rule::All;
    editor.label(editor.within({16.5, 5.4, 1.0}, 1.5), 7, true);
    CHECK(editor.next_object() == top + 2);
    editor.show({0});       // an edited frame keeps its labels while it is not shown
    CHECK(document->loaded(15));
    editor.show({1});
    CHECK_FALSE(document->loaded(0));
    CHECK(editor.dirty_frames() == std::set<std::size_t>{15});
    CHECK(editor.undo());   // also of a frame that is not shown
    CHECK_FALSE(editor.dirty());
    fs::remove_all(folder);
}

TEST_CASE("the undo journal stays within its limit and drops the oldest steps") {
    const auto document = session::Document::open((kGolden / "tracking" / "street").string());
    LabelEditor editor(*document);
    editor.show({1});
    editor.rule = Rule::All;
    const auto every = editor.all();
    const std::size_t step = session::count(every) * 8;
    editor.set_undo_limit(step * 5 / 2);
    for (std::uint16_t number = 1; number <= 6; ++number) CHECK(editor.assign(every, number, std::nullopt) == session::count(every));
    CHECK(memory::Ledger::instance().used(memory::Category::Undo) <= step * 5 / 2);
    std::size_t steps = 0;
    while (editor.undo()) ++steps;
    CHECK(steps == 2);
    CHECK(document->frame(1).cls(every[0].ids[0]) == 4);
    // a failed write into a step leaves nothing behind
    CHECK_THROWS(editor.assign(every, std::nullopt, 70'000u));
    CHECK_THROWS(editor.edit_boxes(1));
}

TEST_CASE("labels of a single file are kept beside it or inside it, and come back") {
    const fs::path path = fs::temp_directory_path() / "mapbarber_single.pcd";
    for (const char* suffix : {"", ".labels.npz", ".labels.yaml", ".boxes.json"}) fs::remove(path.string() + suffix);
    std::ofstream(path) << "VERSION 0.7\nFIELDS x y z intensity\nSIZE 4 4 4 4\nTYPE F F F F\nCOUNT 1 1 1 1\nWIDTH 6\nHEIGHT 1\nVIEWPOINT 0 0 0 1 0 0 0\n"
                           "POINTS 6\nDATA ascii\n0 0 0 1\n1 0 0 2\n0 1 0 3\n1 1 1 4\n5 5 5 5\n6 5 5 6\n";
    const std::string original = bytes_of(path);
    const auto edit = [&](bool inside) {
        const auto document = session::Document::open(path.string());
        LabelEditor editor(*document);
        editor.show({0});
        editor.rule = Rule::All;
        editor.label(editor.within({0.5, 0.5, 0.3}, 2.0), 5, true);
        editor.select(editor.within({0.5, 0.5, 0.3}, 2.0), Select::Replace);
        REQUIRE(editor.box_from_selection({}));
        editor.save(inside);
        CHECK_FALSE(editor.dirty());
    };
    const auto check = [&] {
        const auto document = session::Document::open(path.string());
        auto& frame = document->frame(0);
        CHECK((frame.cls(0) == 5 && frame.cls(3) == 5 && frame.cls(4) == 0));
        CHECK(frame.object(1) == 1);
        CHECK(frame.boxes.size() == 1);
        CHECK(document->classes().name(5) == "furniture");
    };
    edit(false);
    CHECK(bytes_of(path) == original);  // beside it: the cloud itself is not touched
    check();
    for (const char* suffix : {".labels.npz", ".boxes.json"}) fs::remove(path.string() + suffix);
    edit(true);
    CHECK_FALSE(fs::exists(path.string() + ".labels.npz"));
    CHECK(io::read_cloud(path).has("label"));
    CHECK(io::read_cloud(path).has("intensity"));
    check();
    for (const char* suffix : {"", ".labels.npz", ".labels.yaml", ".boxes.json"}) fs::remove(path.string() + suffix);
}

TEST_CASE("the review tools, suggestions from frame to frame and from files, and points beside boxes as in the Python editor") {
    const fs::path folder = copy_of_street("mapbarber_review_test");
    {
        std::ifstream in(kGolden / "review" / "expected.json");
        const json steps = json::parse(in);
        const auto document = session::Document::open(folder.string());
        LabelEditor editor(*document);
        editor.show({0, 1, 2, 3});
        editor.rule = Rule::Unlabeled;
        labels::AutoBoxSettings settings;
        settings.gap = 0.5;
        labels::AutoBoxes boxes(editor, settings);
        State state;
        const auto words_of = [&](std::size_t index) {
            const auto& frame = document->frame(index);
            return frame.labels.empty() ? std::vector<std::uint32_t>(frame.size()) : std::vector<std::uint32_t>(frame.labels.begin(), frame.labels.end());
        };
        for (std::size_t index = 0; index < document->size(); ++index) state.words[index] = words_of(index), state.pending[index].assign(document->frame(index).size(), false);
        const State start = state;
        std::size_t points = 0;
        for (std::size_t number = 0; number < steps.size(); ++number) {
            const auto& want = steps[number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << what << " " << how.dump());
            editor.hidden = how.value("hidden", std::set<std::uint16_t>{});
            std::size_t changed = 0;
            for (const auto& [key, part] : want["changed"].items()) {
                const auto frame = std::stoul(key);
                const bool by_hand = what == "write";
                const LabelEditor::Step step(editor);
                for (std::size_t k = 0; k < part["ids"].size(); ++k) {
                    const auto p = part["ids"][k].get<std::uint32_t>();
                    const auto cls = part["cls"][k].get<std::uint16_t>();
                    const auto object = part["inst"][k].get<std::uint32_t>();
                    state.words[frame][p] = cls | (object << 16), state.pending[frame][p] = part["pending"][k].get<bool>(), ++changed;
                    if (by_hand) editor.assign({{frame, {p}}}, cls, object);
                }
            }
            if (how.value("boxes", false)) {
                const LabelEditor::Step step(editor);
                for (const auto index : editor.shown()) {
                    auto& mine = editor.edit_boxes(index);
                    for (std::size_t b = 0; b < mine.size(); ++b)
                        for (std::size_t a = 0; a < 3; ++a) mine[b].size[a] = want["boxes"][std::to_string(index)][b]["size"][a].get<double>();
                }
            }
            if (what == "strays") {
                session::Points found;
                for (const auto& [where, ids] : boxes.strays()) {
                    if (found.empty() || found.back().frame != where.first) found.push_back({where.first, {}});
                    found.back().ids.insert(found.back().ids.end(), ids.begin(), ids.end());
                }
                for (auto& part : found) std::sort(part.ids.begin(), part.ids.end());
                editor.select(found, Select::Replace, true);
            } else if (what == "leftovers") {
                editor.select(boxes.leftovers(), Select::Replace, true);
            } else if (what == "take_leftovers") {
                CHECK(boxes.take_leftovers() == changed);
            } else if (what == "disagreeing") {
                editor.select(editor.disagreeing(), Select::Replace, true);
            } else if (what == "islands") {
                editor.select(editor.islands(how["gap"].get<double>(), how["largest"].get<std::size_t>()), Select::Replace, true);
            } else if (what == "conflicts") {
                editor.select(editor.conflicts(how["radius"].get<double>()), Select::Replace, true);
            } else if (what == "fill_gaps") {
                CHECK(editor.fill_gaps(how["radius"].get<double>()) == changed);
            } else if (what == "propagate") {
                std::size_t reports = 0;
                const auto carried = editor.propagate(how["radius"].get<double>(), [&](std::size_t done, std::size_t total) { CHECK((done == reports++ && total == 12)); });
                CHECK(carried.points == changed);
                CHECK(carried.frames == 12);
            } else if (what == "import") {
                const auto read = editor.import_labels(kGolden / "review" / "predicted");
                CHECK(read.points == changed);
                CHECK(read.frames == 4);  // one of the five has another length
                for (const auto& [key, name] : want["classes"].items()) CHECK(document->classes().name(static_cast<std::uint16_t>(std::stoul(key))) == name.get<std::string>());
            } else {
                REQUIRE((what == "start" || what == "write"));
            }
            points += changed;
            same(editor, state, want);
            for (std::size_t index = 4; index < document->size(); ++index) {
                INFO("frame " << index << ", not shown");
                CHECK(words_of(index) == state.words[index]);
                const auto& frame = document->frame(index);
                std::size_t wrong = 0;
                for (std::size_t p = 0; p < frame.size(); ++p) wrong += static_cast<std::size_t>(frame.suggested(p) != state.pending[index][p]);
                CHECK(wrong == 0);
            }
        }
        CHECK(points > 60'000);
        while (editor.undo()) {}
        for (std::size_t index = 0; index < document->size(); ++index) CHECK(words_of(index) == start.words.at(index));
        CHECK_FALSE(editor.dirty());
        // a single file is for the one frame shown, and says so otherwise
        CHECK_THROWS(editor.import_labels(kGolden / "review" / "predicted" / "000002.label"));
        editor.show({2});
        CHECK(editor.import_labels(kGolden / "review" / "predicted" / "000002.label").points > 0);
        CHECK_THROWS(editor.import_labels(folder / "labels" / "nothing.label"));
    }
    fs::remove_all(folder);
}

TEST_CASE("what is open is exported as it is, saved or not, and never over the scans") {
    const fs::path folder = copy_of_street("mapbarber_export_test"), out = fs::temp_directory_path() / "mapbarber_export_out";
    fs::remove_all(out);
    const auto files_below = [](const fs::path& root) {
        std::map<std::string, std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(root))
            if (entry.is_regular_file()) files[entry.path().lexically_relative(root).string()] = bytes_of(entry.path());
        return files;
    };
    exporting::Wanted every;
    every.tracklets = every.nuscenes = true;
    {
        const auto document = session::Document::open(folder.string());
        LabelEditor editor(*document);
        editor.show({0, 1});
        editor.rule = Rule::All;
        editor.label(editor.within({10.0, 3.0, 0.8}, 3.0), 4, true);
        session::BoxOptions options;
        options.min_points = 8;
        CHECK(editor.boxes_for_class(4, options).boxes > 0);
        const auto waiting = editor.within({0.0, 0.0, 0.0}, 8.0);
        CHECK(editor.assign(waiting, std::uint16_t{1}, std::nullopt, true) > 0);
        const auto open_files = files_below(folder);

        const auto unsaved = editor.export_to(out / "unsaved", every);
        CHECK(unsaved.frames == document->size());
        CHECK(unsaved.points_left_out == editor.suggestions());
        CHECK(unsaved.boxes > 0);
        CHECK(files_below(folder) == open_files);  // exporting saves nothing
        CHECK(editor.dirty());
        exporting::Wanted too = every;
        too.pending = true;
        CHECK(editor.export_to(out / "pending", too).points_left_out == 0);

        for (const fs::path& bad : {folder, folder / "velodyne", folder.parent_path()}) {
            INFO(bad);
            CHECK_THROWS(editor.export_to(bad, every));
        }
        CHECK(files_below(folder) == open_files);
        editor.reject();
        editor.save();
    }
    // the same labels, read back from the files the editor saved
    const auto sequence = datasets::open_sequence(folder.string());
    auto classes = exporting::classes_of(*sequence);
    exporting::export_standard(*sequence, classes, every, out / "saved");
    const auto a = files_below(out / "unsaved"), b = files_below(out / "saved"), c = files_below(out / "pending");
    CHECK(a.size() > 100);
    REQUIRE(a.size() == b.size());
    for (const auto& [name, bytes] : b) {
        INFO(name);
        REQUIRE(a.count(name));
        const bool same_bytes = a.at(name) == bytes;
        CHECK(same_bytes);
    }
    const bool same_labels = a.at("labels/000000.label") == c.at("labels/000000.label");
    CHECK_FALSE(same_labels);
    fs::remove_all(out), fs::remove_all(folder);
}

TEST_CASE("labeling one frame only: labels go on that frame, clearing is not held back") {
    const fs::path folder = copy_of_street("mapbarber_paint_frame_test");
    const auto document = session::Document::open(folder.string());
    LabelEditor editor(*document);
    editor.show({0, 1});
    editor.rule = Rule::All;
    const auto all = editor.all();
    REQUIRE(all.size() == 2);
    editor.paint_frame = 1;
    const auto labeled = editor.label(all, 3, false);
    CHECK(labeled.changed == all[1].ids.size());
    CHECK(labeled.kept == all[0].ids.size());
    for (const auto p : all[0].ids) CHECK(document->frame(0).cls(p) != 3);
    for (const auto p : all[1].ids) CHECK(document->frame(1).cls(p) == 3);
    editor.paint_frame = 0;
    const auto cleared = editor.label(all, labels::kUnlabeled, false);  // clears frame 1 too
    CHECK(cleared.kept == 0);
    for (const auto p : all[1].ids) CHECK(document->frame(1).cls(p) == labels::kUnlabeled);
    fs::remove_all(folder);
}

TEST_CASE("labels only: beside a single cloud, refused once points are deleted") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_labels_only_test";
    fs::remove_all(folder);
    fs::create_directories(folder);
    const fs::path cloud = folder / "cloud.pcd";
    fs::copy_file(kGolden / "formats" / "inputs" / "organized.pcd", cloud);
    const std::string before = bytes_of(cloud);
    {
        const auto document = session::Document::open(cloud.string());
        LabelEditor editor(*document);
        editor.show({0});
        editor.rule = Rule::All;
        editor.label(editor.all(), 4, false);
        CHECK(editor.save_labels_only());
        CHECK(bytes_of(cloud) == before);  // the cloud itself is left alone
        const auto read = io::read_label_file(cloud.string() + ".labels.npz", document->frame(0).size());
        CHECK(std::all_of(read.cls.begin(), read.cls.end(), [](std::uint16_t c) { return c == 4; }));
        CHECK_FALSE(editor.dirty());
        const auto first = editor.all();
        editor.remove({{first[0].frame, {first[0].ids.front()}}});
        fs::remove(cloud.string() + ".labels.npz");
        CHECK_FALSE(editor.save_labels_only());
        CHECK_FALSE(fs::exists(cloud.string() + ".labels.npz"));
    }
    fs::remove_all(folder);
}

TEST_CASE("exported boxes are those Python's \"Export boxes…\" writes") {
    const auto path = datasets::join((kGolden / "datasets" / "kitti_tracking" / "training").string(), "0000");
    const auto document = session::Document::open(path);
    LabelEditor editor(*document);
    std::vector<std::size_t> every(document->size());
    std::iota(every.begin(), every.end(), std::size_t{0});
    editor.show(every);
    CHECK(labels::python_json(editor.boxes_shown(), 1, false) == bytes_of(kGolden / "box_export" / "kitti_tracking_0000.boxes.json"));
}

TEST_CASE("any numeric field can colour the points, in place of intensity") {
    const auto document = session::Document::open((kGolden / "formats" / "inputs" / "organized.pcd").string());
    CHECK(document->number_fields() == std::vector<std::string>{"intensity", "stamp"});  // not x y z, arrays or labels
    const auto table = io::read_cloud(kGolden / "formats" / "inputs" / "organized.pcd");
    const auto& frame = document->frame(0);
    for (std::size_t p = 0; p < table.size(); ++p) CHECK(frame.points()[p].intensity == static_cast<float>(table.get(p, *table.find("intensity"))));
    document->colour_by("stamp");
    CHECK(document->coloured_field() == "stamp");
    for (std::size_t p = 0; p < table.size(); ++p) CHECK(frame.points()[p].intensity == static_cast<float>(table.get(p, *table.find("stamp"))));
    document->colour_by("intensity");
    for (std::size_t p = 0; p < table.size(); ++p) CHECK(frame.points()[p].intensity == static_cast<float>(table.get(p, *table.find("intensity"))));
}

// ---- the same two sessions through the tools a language model is given (session/commands.hpp, MCP step M2): every
// step a person takes in the editor is one call; what the goldens do to set a scene - writing given point numbers,
// which no tool offers - is done on the editor behind the tools.

namespace {
json done(session::Commands& commands, const char* tool, json arguments) {
    const json answer = commands.call(tool, arguments);
    INFO(tool << " " << arguments.dump() << " -> " << answer.dump().substr(0, 300));
    REQUIRE(answer["ok"] == true);
    return answer["result"];
}
}  // namespace

TEST_CASE("the labeling session through the tools: the same state after every step, undo and redo, and the same files") {
    const fs::path folder = copy_of_street("mapbarber_editing_tools_test");
    for (const char* name : {"labels/000005.label", "labels/000015.label", "boxes/000005.json", "boxes/000015.json"}) fs::remove(folder / name);
    {
        std::ifstream in(kGolden / "editing" / "expected.json");
        const json steps = json::parse(in);
        session::Commands commands({folder}, {}, {.edits = true, .writes = true});
        done(commands, "open", {{"path", folder.string()}, {"first_frame", 0}, {"last_frame", 3}});
        LabelEditor& editor = *commands.editor();
        State state;
        for (const auto index : editor.shown()) {
            const auto& frame = editor.document().frame(index);
            state.words[index] = frame.labels.empty() ? std::vector<std::uint32_t>(frame.size()) : std::vector<std::uint32_t>(frame.labels.begin(), frame.labels.end());
            state.pending[index].assign(frame.size(), false);
        }
        const State start = state;
        for (std::size_t number = 0; number < steps.size(); ++number) {
            const auto& want = steps[number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << what << " " << how.dump());
            json rules = json::object();
            for (const char* key : {"rule", "rule_class", "locked", "hidden"})
                if (how.contains(key)) rules[key] = how[key];
            if (!rules.empty()) done(commands, "rules", rules);
            const std::size_t least = how.value("min_points", std::size_t{20});
            if (what == "select") {
                done(commands, "select", {{"by", "sphere"}, {"centre", how["centre"]}, {"radius", how["radius"]}, {"how", how["how"]}});
            } else if (what == "clear_some") {  // not a tool: the first points of a class, by their numbers
                auto some = editor.with_class(how["cls"].get<std::uint16_t>());
                some.resize(1), some[0].ids.resize(how["first"].get<std::size_t>());
                editor.assign(some, std::uint16_t{0}, 0u);
            } else if (what == "selection_back") {
                CHECK(done(commands, "select", {{"by", "back"}})["done"] == true);
            } else if (what == "rectangle") {
                done(commands, "select", {{"by", "rectangle"}, {"eye", how["eye"]}, {"focus", how["focus"]}, {"up", how["up"]}, {"width", how["width"]}, {"height", how["height"]},
                                          {"a", how["a"]}, {"b", how["b"]}, {"front_only", how["front"]}});
            } else if (what == "label_selection") {
                done(commands, "label", {{"class", how["number"]}, {"as", "label"}});
            } else if (what == "label") {
                done(commands, "label", {{"class", how["number"]}, {"where", "sphere"}, {"centre", how["centre"]}, {"radius", how["radius"]}, {"as", "label"}});
            } else if (what == "smart") {
                done(commands, "select", {{"by", "smart"}, {"point", how["point"]}, {"mode", how["mode"]}, {"gap", how["gap"]}, {"bend", how.contains("bend") ? how["bend"] : json(0)}});
            } else if (what == "boxes_for_class") {
                done(commands, "boxes", {{"action", "for_class"}, {"class", how["number"]}, {"min_points", least}});
            } else if (what == "split_objects") {
                done(commands, "objects", {{"action", "split"}, {"class", how["number"]}, {"min_points", least}});
            } else if (what == "box_from_selection") {
                CHECK(done(commands, "boxes", {{"action", "from_selection"}, {"min_points", least}})["frame"] == 3);
            } else if (what == "boxes_for_objects") {
                done(commands, "boxes", {{"action", "for_objects"}, {"min_points", least}});
            } else if (what == "refit") {
                CHECK(done(commands, "boxes", {{"action", "refit"}, {"frame", how["frame"]}, {"box", how["box"]}, {"min_points", least}})["done"] == true);
            } else if (what == "delete_box") {
                done(commands, "boxes", {{"action", "delete"}, {"frame", how["frame"]}, {"box", how["box"]}});
            } else if (what == "dissolve") {
                done(commands, "objects", {{"action", "dissolve"}, {"object", how["object"]}});
            } else if (what == "merge") {
                done(commands, "objects", {{"action", "merge_selection"}});
            } else if (what == "suggest") {
                CHECK(done(commands, "label", {{"class", how["number"]}, {"where", "sphere"}, {"centre", how["centre"]}, {"radius", how["radius"]}})["as"] == "suggestion");
            } else if (what == "accept") {
                CHECK(done(commands, "info", json::object())["suggested_points"].get<std::size_t>() > 0);
                CHECK(done(commands, "suggestions", {{"action", "accept"}, {"score", how["score"]}})["changed"].get<std::size_t>() > 0);
                CHECK(done(commands, "info", json::object())["suggested_points"] == 0);
            } else if (what == "reject") {
                done(commands, "suggestions", {{"action", "reject"}});
            } else if (what == "next_unlabeled") {
                done(commands, "select", {{"by", "problem"}, {"kind", "next_unlabeled"}, {"gap", how["gap"]}});
            } else {
                REQUIRE(what == "start");
            }
            std::size_t next = 0;
            for (const auto& [key, ids] : want["changed"].items())
                for (const auto& id : ids) {
                    const auto frame = std::stoul(key), p = id.get<std::size_t>();
                    state.words[frame][p] = want["cls"][next].get<std::uint32_t>() | (want["inst"][next].get<std::uint32_t>() << 16);
                    state.pending[frame][p] = want["pending"][next].get<bool>(), ++next;
                }
            same(editor, state, want);
        }
        // all the way back and forward again, a call a step
        std::size_t undoable = 0, again = 0;
        while (done(commands, "history", {{"action", "undo"}})["done"] == true) ++undoable;
        CHECK(undoable > 12);
        done(commands, "select", {{"by", "none"}});
        json first = steps[0];
        same(editor, start, first);
        CHECK(done(commands, "info", json::object())["unsaved_changes"] == false);
        while (done(commands, "history", {{"action", "redo"}})["done"] == true) ++again;
        CHECK(again == undoable);
        json last = steps.back();
        for (auto& [_, ids] : last["selected"].items()) ids = json::array();
        same(editor, state, last);

        // saving: first what would be written, then - with the word that answer gave - the files themselves
        const auto preview = done(commands, "save", json::object());
        CHECK(preview["written"] == false);
        CHECK(preview["would_write"]["count"] == 10);  // labels and boxes of four frames, the classes, the journal
        CHECK(preview["would_write"]["items"][0] == json{{"data", "labels/000000.label"}});
        CHECK(preview["would_write"]["items"][9] == json{{"data", "mcp_journal.jsonl"}});
        CHECK_FALSE(fs::exists(folder / "labels" / "000001.label"));
        CHECK_FALSE(fs::exists(folder / "mcp_journal.jsonl"));
        CHECK(commands.call("save", {{"confirm", "certainly"}})["error"]["code"] == "invalid_argument");
        CHECK_FALSE(fs::exists(folder / "labels" / "000001.label"));
        const auto saved = done(commands, "save", {{"confirm", preview["confirm"]}});
        CHECK((saved["written"] == true && saved["files"] == 10 && saved["unsaved_changes"] == false));
        for (const char* name : {"000000", "000001", "000002", "000003"}) {
            INFO(name);
            CHECK(bytes_of(folder / "labels" / (std::string(name) + ".label")) == bytes_of(kGolden / "editing" / "saved" / "labels" / (std::string(name) + ".label")));
            const auto mine = json::parse(bytes_of(folder / "boxes" / (std::string(name) + ".json"))), theirs = json::parse(bytes_of(kGolden / "editing" / "saved" / "boxes" / (std::string(name) + ".json")));
            CHECK(mine["frame"] == theirs["frame"]);
            CHECK(mine["boxes"].size() == theirs["boxes"].size());
        }
        CHECK(bytes_of(folder / "labels.yaml") == bytes_of(kGolden / "editing" / "saved" / "labels.yaml"));
        // what was done through the tools is on record, call by call
        std::ifstream journal(folder / "mcp_journal.jsonl");
        std::size_t entries = 0, summaries = 0;
        std::string last_at;
        for (std::string line; std::getline(journal, line);) {
            const auto entry = json::parse(line);
            CHECK(entry["source"] == "mcp");
            if (entry.contains("summary")) {  // what the whole session took: every call, and the time
                ++summaries;
                CHECK(entry["summary"]["changing_calls"] == commands.journal().size());
                CHECK(entry["summary"]["calls"].get<std::size_t>() > commands.journal().size());  // looking counts as well
                CHECK(entry["summary"]["tool_seconds"].get<double>() > 0);
                CHECK(entry["summary"]["seconds_since_first_call"].get<double>() >= entry["summary"]["tool_seconds"].get<double>());
                continue;
            }
            ++entries;
            CHECK((entry.contains("tool") && entry.contains("arguments") && entry.contains("saved")));
            // when each change was made, and how long its tool took: in order
            const std::string at = entry["at"].get<std::string>();
            CHECK((at.size() == 24 && at[10] == 'T' && at.back() == 'Z'));
            CHECK(at >= last_at);
            last_at = at;
            CHECK(entry["ms"].get<double>() >= 0);
        }
        CHECK(entries == commands.journal().size());
        CHECK(entries > 40);
        CHECK(summaries == 1);
        CHECK_FALSE(done(commands, "info", json::object()).contains("session"));  // only when asked for
        const auto session = done(commands, "info", {{"timing", true}})["session"];
        CHECK(session["calls"].get<std::size_t>() > entries);
        CHECK(session["failed"] == 1);  // the save with a wrong word
        // the word of a save does not serve a second time
        CHECK(commands.call("save", {{"confirm", preview["confirm"]}})["error"]["code"] == "invalid_argument");
    }
    fs::remove_all(folder);
}

TEST_CASE("the review session through the tools: problems chosen, gaps filled, labels carried and read, as in the Python editor") {
    const fs::path folder = copy_of_street("mapbarber_review_tools_test");
    {
        std::ifstream in(kGolden / "review" / "expected.json");
        const json steps = json::parse(in);
        session::Commands commands({folder, kGolden / "review"}, {}, {.edits = true, .writes = false});
        done(commands, "open", {{"path", folder.string()}, {"first_frame", 0}, {"last_frame", 3}});
        LabelEditor& editor = *commands.editor();
        auto& document = editor.document();
        State state;
        const auto words_of = [&](std::size_t index) {
            const auto& frame = document.frame(index);
            return frame.labels.empty() ? std::vector<std::uint32_t>(frame.size()) : std::vector<std::uint32_t>(frame.labels.begin(), frame.labels.end());
        };
        for (std::size_t index = 0; index < document.size(); ++index) state.words[index] = words_of(index), state.pending[index].assign(document.frame(index).size(), false);
        std::size_t points = 0, reports = 0;
        commands.progress = [&](std::size_t, std::size_t total) { reports += total == 12; };
        for (std::size_t number = 0; number < steps.size(); ++number) {
            const auto& want = steps[number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << what << " " << how.dump());
            done(commands, "rules", {{"hidden", how.value("hidden", json::array())}});
            std::size_t changed = 0;
            for (const auto& [key, part] : want["changed"].items()) {
                const auto frame = std::stoul(key);
                const LabelEditor::Step step(editor);
                for (std::size_t k = 0; k < part["ids"].size(); ++k) {
                    const auto p = part["ids"][k].get<std::uint32_t>();
                    const auto cls = part["cls"][k].get<std::uint16_t>();
                    const auto object = part["inst"][k].get<std::uint32_t>();
                    state.words[frame][p] = cls | (object << 16), state.pending[frame][p] = part["pending"][k].get<bool>(), ++changed;
                    if (what == "write") editor.assign({{frame, {p}}}, cls, object);  // not a tool: given point numbers
                }
            }
            if (how.value("boxes", false)) {  // nor is this one: sizes typed into boxes
                const LabelEditor::Step step(editor);
                for (const auto index : editor.shown()) {
                    auto& mine = editor.edit_boxes(index);
                    for (std::size_t b = 0; b < mine.size(); ++b)
                        for (std::size_t a = 0; a < 3; ++a) mine[b].size[a] = want["boxes"][std::to_string(index)][b]["size"][a].get<double>();
                }
            }
            if (what == "strays" || what == "leftovers" || what == "disagreeing") {
                done(commands, "select", {{"by", "problem"}, {"kind", what}});
            } else if (what == "take_leftovers") {
                CHECK(done(commands, "objects", {{"action", "take_leftovers"}})["changed"] == changed);
            } else if (what == "islands") {
                done(commands, "select", {{"by", "problem"}, {"kind", "islands"}, {"gap", how["gap"]}, {"largest", how["largest"]}});
            } else if (what == "conflicts") {
                done(commands, "select", {{"by", "problem"}, {"kind", "conflicts"}, {"radius", how["radius"]}});
            } else if (what == "fill_gaps") {
                CHECK(done(commands, "suggestions", {{"action", "fill_gaps"}, {"radius", how["radius"]}})["changed"] == changed);
            } else if (what == "propagate") {
                const auto carried = done(commands, "suggestions", {{"action", "propagate"}, {"radius", how["radius"]}});
                CHECK((carried["points"] == changed && carried["frames"] == 12));
                CHECK(reports == 12);
            } else if (what == "import") {
                const auto read = done(commands, "suggestions", {{"action", "import"}, {"path", (kGolden / "review" / "predicted").string()}});
                CHECK((read["points"] == changed && read["frames"] == 4));
                for (const auto& [key, name] : want["classes"].items()) CHECK(document.classes().name(static_cast<std::uint16_t>(std::stoul(key))) == name.get<std::string>());
            } else {
                REQUIRE((what == "start" || what == "write"));
            }
            points += changed;
            same(editor, state, want);
            for (std::size_t index = 4; index < document.size(); ++index) {
                INFO("frame " << index << ", not shown");
                CHECK(words_of(index) == state.words[index]);
            }
        }
        CHECK(points > 60'000);
        // without leave to write, the tools for it are not there at all
        CHECK(commands.call("save", json::object())["error"]["code"] == "unknown_tool");
        CHECK(commands.call("export", {{"folder", (folder / "out").string()}, {"formats", {"semantic"}}})["error"]["code"] == "unknown_tool");
    }
    fs::remove_all(folder);
}
