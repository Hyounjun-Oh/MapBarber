// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Feather files and Argoverse 2 logs against tests/golden/argoverse, made by the Python version with pyarrow.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "mapbarber/datasets/argoverse.hpp"
#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/feather.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {
const fs::path kAv = fs::path(MAPBARBER_GOLDEN_DIR) / "argoverse";

json expected() {
    std::ifstream in(kAv / "expected.json");
    return json::parse(in);
}
std::string rel(const fs::path& p) { return fs::relative(p, kAv).string(); }

bool same(double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); }
}  // namespace

TEST_CASE("feather files: every column type in every compression, as pyarrow reads them") {
    const auto want = expected()["feather"];
    for (const char* name : {"lz4", "zstd", "plain", "chunks"}) {
        INFO(name);
        const auto table = io::read_feather(kAv / "feather" / (std::string(name) + ".feather"));
        CHECK(table.rows == want["rows"].get<std::size_t>());
        for (const auto& skipped : want["skipped"]) CHECK(table.find(skipped.get<std::string>()) == nullptr);
        CHECK(table.columns.size() == want["columns"].size());
        for (const auto& [column, values] : want["columns"].items()) {
            INFO(column);
            const auto& got = table.at(column);
            REQUIRE(got.size() == values.size());
            for (std::size_t r = 0; r < values.size(); ++r) {
                INFO("row " << r);
                const auto& v = values[r];
                if (got.kind == io::FeatherColumn::Kind::Text) {
                    CHECK(got.texts[r] == (v.is_null() ? std::string() : v.get<std::string>()));
                } else if (got.kind == io::FeatherColumn::Kind::Real) {
                    CHECK(same(got.reals[r], v.is_null() ? std::nan("") : v.get<double>()));
                } else if (v.is_boolean()) {
                    CHECK(got.integers[r] == (v.get<bool>() ? 1 : 0));
                } else if (column == "u64") {
                    CHECK(static_cast<std::uint64_t>(got.integers[r]) == v.get<std::uint64_t>());
                } else {
                    CHECK(got.integers[r] == (v.is_null() ? 0 : v.get<std::int64_t>()));
                }
            }
        }
    }
    // pyarrow names its texts with bytes as they are: latin-1 here keeps them one character a byte
    const auto raw = io::read_feather(kAv / "feather" / "plain.feather").at("raw");
    CHECK(raw.texts[0] == std::string("\x00\x01", 2));
    CHECK_THROWS(io::read_feather(kAv / "feather" / "damaged.feather"));
    CHECK_THROWS(io::read_feather(kAv / "feather" / "v1.feather"));
    CHECK_THROWS(io::read_feather(kAv / "expected.json"));
    CHECK_THROWS(io::read_feather(kAv / "feather" / "nothing.feather"));
}

TEST_CASE("Argoverse 2 logs and splits are found as in Python") {
    const auto all = expected();
    for (const auto& [path, want] : all["find"].items()) {
        INFO(path);
        const auto found = datasets::argoverse::find(kAv / path);
        if (want.is_null()) {
            CHECK_FALSE(found.has_value());
        } else {
            REQUIRE(found.has_value());
            CHECK(rel(found->root) == want["root"].get<std::string>());
            CHECK(found->parts == want["parts"].get<std::vector<std::string>>());
            CHECK(found->chosen == (want["chosen"].is_null() ? std::nullopt : std::optional<std::string>(want["chosen"].get<std::string>())));
        }
        CHECK(datasets::parts((kAv / path).string()) == all["parts"][path].get<std::vector<std::string>>());
    }
}

TEST_CASE("Argoverse 2 logs open as in Python: sweeps, poses and cuboids") {
    const auto all = expected();
    const fs::path split = kAv / "av2" / "val";
    for (const auto& [key, want] : all["sequences"].items()) {
        INFO(key);
        const std::string path = key == "first" ? split.string() : datasets::join(split.string(), "7fab2350-7eaf-3b7e-a39d-6937a4c1bede");
        const auto sequence = datasets::open_sequence(path);
        const auto* log = dynamic_cast<const datasets::argoverse::ArgoverseSequence*>(sequence.get());
        REQUIRE(log != nullptr);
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
                    CHECK(std::abs((*sequence->poses())[i](r, c) - want["poses"][i][r][c].get<double>()) < 1e-12);
                    CHECK(std::abs(log->global_pose(i)(r, c) - want["globals"][i][r][c].get<double>()) < 1e-12);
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
                    CHECK(boxes[b].center[a] == w["center"][a].get<double>());
                    CHECK(boxes[b].size[a] == w["size"][a].get<double>());
                }
                CHECK(std::abs(boxes[b].yaw - w["yaw"].get<double>()) < 1e-12);
                CHECK(boxes[b].extra["source"] == w["source"]);
            }
            const auto table = sequence->load(i);
            const auto& points = want["points"][i];
            REQUIRE(table.size() == points["x"].size());
            CHECK(table.fields().size() == points.size());
            for (const auto& [field, values] : points.items())
                for (std::size_t p = 0; p < table.size(); ++p) CHECK(table.get(p, *table.find(field)) == values[p].get<double>());
            CHECK_FALSE(sequence->has_labels(i));
            const auto labels = sequence->labels(i);
            CHECK(std::vector<std::uint16_t>(labels.cls.span().begin(), labels.cls.span().end()) == want["labels"][i][0].get<std::vector<std::uint16_t>>());
            CHECK(std::vector<std::uint32_t>(labels.inst.span().begin(), labels.inst.span().end()) == want["labels"][i][1].get<std::vector<std::uint32_t>>());
        }
        CHECK(classes.dumps() == want["classes_after"].get<std::string>());
    }
    CHECK_THROWS(datasets::open_sequence(datasets::join(split.string(), "not-a-log")));
}
