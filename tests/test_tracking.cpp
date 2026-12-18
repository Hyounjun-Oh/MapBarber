// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Automatic 3D box labeling against tests/golden/tracking: tracking.py on made-up objects, and the editor's own
// track_boxes / track_again on the demo street, both run by the Python version.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "mapbarber/algo/clusters.hpp"
#include "mapbarber/algo/tracking.hpp"
#include "mapbarber/io/npy.hpp"
#include "mapbarber/labels/auto_boxes.hpp"
#include "mapbarber/memory/ledger.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;

namespace {
const fs::path kTracking = fs::path(MAPBARBER_GOLDEN_DIR) / "tracking";
// Fits are iterated to steps of 1e-4 m; numpy and Eigen round the sums inside differently in the last bits.
constexpr double kFit = 1e-6;

const json& expected() {
    static const json all = [] {
        std::ifstream in(kTracking / "expected.json");
        return json::parse(in);
    }();
    return all;
}

std::vector<double> points(const std::string& name) {
    const auto array = io::read_npy(kTracking / "cases" / (name + ".npy"));
    std::vector<double> out(array.count());
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = array.value(i);
    return out;
}

algo::UprightBox box_from(const json& j) {
    return {j["center"].get<std::array<double, 3>>(), j["size"].get<std::array<double, 3>>(), j["yaw"].get<double>()};
}

double apart(double a, double b) { return std::abs(std::remainder(a - b, 2 * 3.14159265358979323846)); }

void same_shape(const auto& box, const json& want, double tolerance) {
    for (std::size_t a = 0; a < 3; ++a) {
        CHECK(std::abs(box.center[a] - want["center"][a].get<double>()) < tolerance);
        CHECK(std::abs(box.size[a] - want["size"][a].get<double>()) < tolerance);
    }
    CHECK(apart(box.yaw, want["yaw"].get<double>()) < tolerance);
}

void same_state(session::LabelEditor& editor, const json& want) {
    for (const auto frame : editor.shown()) {
        INFO("frame " << frame);
        const std::string key = std::to_string(frame);
        const auto& shown = editor.document().frame(frame);
        const auto& boxes = want["boxes"][key];
        REQUIRE(shown.boxes.size() == boxes.size());
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            const auto& mine = shown.boxes[b];
            INFO("object " << mine.instance);
            CHECK(mine.cls == boxes[b]["class"].get<int>());
            CHECK(mine.instance == boxes[b]["instance"].get<std::uint32_t>());
            same_shape(mine, boxes[b], 1e-5);
            for (const char* field : {"points", "left", "key"}) {
                CHECK(mine.extra.contains(field) == boxes[b].contains(field));
                if (boxes[b].contains(field)) CHECK(json(mine.extra[field]) == boxes[b][field]);
            }
            CHECK(mine.extra.contains("score") == boxes[b].contains("score"));
            if (boxes[b].contains("score")) CHECK(std::abs(mine.extra["score"].get<double>() - boxes[b]["score"].get<double>()) < 0.0011);
        }
        std::vector<std::size_t> labeled, pending;
        std::vector<int> cls, inst;
        for (std::size_t p = 0; p < shown.size(); ++p) {
            if (shown.cls(p)) labeled.push_back(p), cls.push_back(shown.cls(p)), inst.push_back(static_cast<int>(shown.object(p)));
            if (shown.suggested(p)) pending.push_back(p);
        }
        const auto& labels = want["labels"][key];
        CHECK(labeled == labels["labeled"].get<std::vector<std::size_t>>());
        CHECK(cls == labels["cls"].get<std::vector<int>>());
        CHECK(inst == labels["inst"].get<std::vector<int>>());
        CHECK(pending == labels["pending"].get<std::vector<std::size_t>>());
    }
}
}  // namespace

TEST_CASE("box overlap, extent and thinning as in Python") {
    for (const auto& item : expected()["iou"]) {
        INFO(item.dump());
        CHECK(std::abs(algo::iou(box_from(item[0]), box_from(item[1])) - item[2].get<double>()) < 1e-12);
    }
    const auto& passing = expected()["cases"]["passing"];
    const auto all = points("passing");
    std::size_t first = 0;
    for (int k = 0; k < 3; ++k) first += passing["counts"][k].get<std::size_t>();
    const algo::Xyz frame(all.data() + 3 * first, 3 * passing["counts"][3].get<std::size_t>());
    same_shape(algo::extent(box_from(expected()["extent"][0]), frame), expected()["extent"][1], 1e-12);
    CHECK(algo::thin(frame, 0.2) == expected()["thin"].get<algo::Indices>());
}

TEST_CASE("points are fitted onto a surface as in Python") {
    const auto& passing = expected()["cases"]["passing"];
    const auto all = points("passing");
    auto frame = [&](int k) {
        std::size_t first = 0;
        for (int i = 0; i < k; ++i) first += passing["counts"][i].get<std::size_t>();
        return std::vector<double>(all.begin() + static_cast<std::ptrdiff_t>(3 * first),
                                   all.begin() + static_cast<std::ptrdiff_t>(3 * (first + passing["counts"][k].get<std::size_t>())));
    };
    for (const auto& item : expected()["register"]) {
        INFO(item["source"] << " -> " << item["target"] << " reach " << item["reach"]);
        auto source = frame(item["source"].get<int>());
        const auto target = frame(item["target"].get<int>());
        for (std::size_t p = 0; p < source.size(); ++p) source[p] += item["shift"][p % 3].get<double>();
        const spatial::KdTree tree(target);
        const auto fit = algo::register_onto(source, target, tree, algo::normals(target, 12).normal, item["reach"].get<double>(),
                                             item["limit"].is_null() ? std::nullopt : std::optional<double>(item["limit"].get<double>()));
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) CHECK(std::abs(fit.move(r, c) - item["move"][r][c].get<double>()) < kFit);
        CHECK(fit.fitness == item["fitness"].get<double>());
        if (item["rms"].is_null()) CHECK(std::isinf(fit.rms));  // no point found a partner
        else CHECK(std::abs(fit.rms - item["rms"].get<double>()) < kFit);
    }
}

TEST_CASE("made-up objects are followed as in Python: the same points, poses, scores and boxes") {
    const auto before = memory::Ledger::instance().total();
    for (const auto& [name, want] : expected()["cases"].items()) {
        INFO(name);
        const auto all = points(name), start = points(name + ".start");
        const auto aside = fs::exists(kTracking / "cases" / (name + ".aside.npy")) ? points(name + ".aside") : std::vector<double>{};
        const auto order = want["order"].get<std::vector<int>>();
        std::map<int, algo::Xyz> frames;
        std::size_t at = 0;
        for (std::size_t k = 0; k < order.size(); ++k) {
            const auto n = want["counts"][k].get<std::size_t>();
            frames[order[k]] = algo::Xyz(all.data() + 3 * at, 3 * n), at += n;
        }
        algo::TrackOptions options;
        const auto& o = want["options"];
        options.rigid = o.value("rigid", true), options.gap = o.value("gap", 0.2), options.fixed = o.value("fixed", false);
        if (o.contains("margin")) options.margin = o["margin"].get<double>();
        algo::FollowSettings settings;
        const auto& r = want["run"];
        settings.reach = r.value("reach", 1.5), settings.gap = r.value("gap", 0.5), settings.trust = r.value("trust", 0.6);
        algo::Track track(box_from(want["box"]), start, options, aside);
        std::size_t tried = 0;
        track.run(order, want["start"].get<int>(), [&](int frame) -> algo::Scene {
            return [xyz = frames[frame]](const algo::UprightBox& search) {
                const algo::InBox within(search);
                algo::NearPoints out;
                for (std::size_t p = 0; p < algo::count(xyz); ++p)
                    if (within(xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2])) {
                        out.ids.push_back(static_cast<std::int64_t>(p));
                        out.xyz.insert(out.xyz.end(), {xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]});
                    }
                return out;
            };
        }, settings, r.contains("directions") ? r["directions"].get<std::vector<int>>() : std::vector<int>{1, -1}, [&] { ++tried; });
        CHECK(tried >= want["found"].size());
        REQUIRE(track.results().size() == want["found"].size());
        for (const auto& [frame, found] : track.results()) {
            INFO("frame " << frame);
            const auto& w = want["found"][std::to_string(frame)];
            REQUIRE(!w.is_null());
            CHECK(found.ids == w["ids"].get<algo::Indices>());
            CHECK(found.left == w["left"].get<std::size_t>());
            CHECK(found.merged == w["merged"].get<bool>());
            CHECK(found.believed == w["believed"].get<bool>());
            CHECK(found.fitness == w["fitness"].get<double>());
            CHECK(std::abs(found.iou - w["iou"].get<double>()) < kFit);
            CHECK(std::abs(found.score - w["score"].get<double>()) < kFit);
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j) CHECK(std::abs(found.pose(i, j) - w["pose"][i][j].get<double>()) < kFit);
        }
        for (const auto& [frame, _] : track.poses()) {
            INFO("frame " << frame);
            same_shape(track.box_in(frame), want["boxes"][std::to_string(frame)], kFit);
            for (std::size_t side = 0; side < 2; ++side)
                for (std::size_t a = 0; a < 3; ++a)
                    CHECK(std::abs(track.extents().at(frame)[side][a] - want["extents"][std::to_string(frame)][side][a].get<double>()) < kFit);
        }
    }
    CHECK(memory::Ledger::instance().total() == before);  // trees and buffers are all given back
}

TEST_CASE("automatic 3D box labeling of the demo street as the Python editor does it") {
    const auto before = memory::Ledger::instance().total();
    {
        std::vector<std::size_t> every(16);
        for (std::size_t i = 0; i < 16; ++i) every[i] = i;
        const auto& street = expected()["street"];
        const auto summary = [&](const labels::AutoBoxSummary& got, const json& want) {
            CHECK(got.started == want["said"][0].get<std::string>().starts_with("status_tracked"));
            if (!got.started) return;
            CHECK(got.followed == want["said"][1]["n"].get<std::size_t>());
            CHECK(got.unsure == want["said"][1]["u"].get<std::size_t>());
        };
        const auto snapshot = [](session::LabelEditor& editor) {
            std::vector<std::uint32_t> out;
            for (const auto frame : editor.shown()) {
                const auto& f = editor.document().frame(frame);
                for (std::size_t p = 0; p < f.size(); ++p) out.push_back((f.labels.empty() ? 0u : f.labels[p]) ^ (f.suggested(p) ? 0x80000000u : 0u));
                for (const auto& box : f.boxes) out.push_back(static_cast<std::uint32_t>(std::hash<std::string>{}(box.extra.dump() + std::to_string(box.center[0]) + std::to_string(box.yaw) + std::to_string(box.instance))));
            }
            return out;
        };
        for (const auto& [name, direction] : {std::pair{"forwards", 1}, std::pair{"backwards", -1}}) {
            INFO(name);
            const auto document = session::Document::open((kTracking / "street").string());
            session::LabelEditor editor(*document);
            editor.show(every);
            const auto start = snapshot(editor);
            labels::AutoBoxes auto_boxes(editor);
            std::size_t last = 0, total = 0;
            const auto got = auto_boxes.track(direction, [&](std::size_t done, std::size_t all) { last = done, total = all; });
            summary(got, street[name]);
            CHECK(got.lost == street[name]["said"][1]["l"].get<std::size_t>());
            CHECK((last > 0 && last <= total));
            same_state(editor, street[name]);
            // the whole run is one undo step, and comes back
            CHECK(editor.dirty());
            CHECK(editor.undo());
            CHECK_FALSE(editor.can_undo());
            CHECK(snapshot(editor) == start);
            CHECK_FALSE(editor.dirty());
            CHECK(editor.redo());
            same_state(editor, street[name]);
        }
        {
            INFO("again");
            const auto& want = street["again"];
            const auto document = session::Document::open((kTracking / "street").string());
            session::LabelEditor editor(*document);
            editor.show(every);
            labels::AutoBoxes auto_boxes(editor);
            auto_boxes.track(1);
            const auto frame = want["frame"].get<std::size_t>();
            auto& boxes = document->frame(frame).boxes;
            std::size_t at = 0;
            while (boxes[at].instance != want["instance"].get<std::uint32_t>()) ++at;
            boxes[at].size = {0.7, 0.6, 1.7}, boxes[at].yaw += 0.1;
            const auto got = auto_boxes.again(frame, at);
            summary(got, want);
            CHECK(got.released == want["said"][1]["r"].get<std::size_t>());
            CHECK(document->name(static_cast<std::size_t>(got.first)) == want["said"][1]["first"].get<std::string>());
            CHECK(document->name(static_cast<std::size_t>(got.last)) == want["said"][1]["last"].get<std::string>());
            same_state(editor, want);
        }
        {
            INFO("nothing to start from");
            const auto document = session::Document::open((kTracking / "street").string());
            session::LabelEditor editor(*document);
            editor.show({3, 4});
            labels::AutoBoxes auto_boxes(editor);
            summary(auto_boxes.track(1), street["nothing"]);
            same_state(editor, street["nothing"]);
            CHECK_FALSE(auto_boxes.again(3, 0).started);
            CHECK_FALSE(editor.can_undo());
        }
    }
    CHECK(memory::Ledger::instance().total() == before);
}
