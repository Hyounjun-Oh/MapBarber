// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Core algorithms against tests/golden/algo: a street scene and what the Python version computes on it.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>

#include "mapbarber/algo/box_fit.hpp"
#include "mapbarber/algo/filters.hpp"
#include "mapbarber/algo/ground.hpp"
#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/io/npy.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/spatial/kdtree.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;

namespace {
const fs::path kAlgo = fs::path(MAPBARBER_GOLDEN_DIR) / "algo";

template <class T>
std::vector<T> load(const std::string& name) {
    const auto array = io::read_npy(kAlgo / (name + ".npy"));
    std::vector<T> out(array.count());
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<T>(array.value(i));
    return out;
}
std::vector<std::int64_t> ints(const std::string& name) {
    const auto array = io::read_npy(kAlgo / (name + ".npy"));
    std::vector<std::int64_t> out(array.count());
    if (out.empty()) return out;
    if (array.type == io::Scalar::I8) std::memcpy(out.data(), array.data.data(), out.size() * 8);
    else for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::int64_t>(array.value(i));
    return out;
}
json expected() {
    std::ifstream in(kAlgo / "expected.json");
    return json::parse(in);
}
const std::vector<double>& scene() {
    static const std::vector<double> xyz = load<double>("scene");
    return xyz;
}
double overlap(std::vector<std::int64_t> a, std::vector<std::int64_t> b) {  // intersection over union
    std::sort(a.begin(), a.end()), std::sort(b.begin(), b.end());
    std::vector<std::int64_t> both, either;
    std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(either));
    return either.empty() ? 1.0 : static_cast<double>(both.size()) / static_cast<double>(either.size());
}
}  // namespace

TEST_CASE("voxels and grids as in Python") {
    const auto& xyz = scene();
    CHECK(algo::voxelize(xyz, 0.1) == ints("voxels"));
    const auto grid = algo::voxels_to_grid(ints("voxels"), 0.1, 0.0, 2.0);
    const auto want = expected()["grid"];
    CHECK(grid.height == want["shape"][0].get<std::size_t>());
    CHECK(grid.width == want["shape"][1].get<std::size_t>());
    CHECK(grid.origin[0] == want["origin"][0].get<double>());
    CHECK(grid.origin[1] == want["origin"][1].get<double>());
    const auto cells = ints("grid_cells");
    CHECK(std::equal(cells.begin(), cells.end(), grid.cells.begin(), [](std::int64_t a, std::uint8_t b) { return a == b; }));
    algo::GridCells plan;
    plan.height = 40, plan.width = 60, plan.resolution = 0.05;
    for (const auto v : ints("plan")) plan.cells.push_back(static_cast<std::uint8_t>(v));
    plan.origin = {1.25, -0.5, 0.0};
    CHECK(algo::grid_to_voxels(plan, 1.0) == ints("walls_square"));
    plan.origin = {1.25, -0.5, 0.3};
    CHECK(algo::grid_to_voxels(plan, 1.0) == ints("walls_turned"));
}

TEST_CASE("point filters as in Python") {
    const auto& xyz = scene();
    CHECK(algo::statistical_outliers(xyz, 16, 2.0) == ints("outliers"));
    CHECK(algo::sparse_points(xyz, 0.3, 4) == ints("sparse"));
    CHECK(algo::downsample_surplus(xyz, 0.25) == ints("downsample"));
}

TEST_CASE("connected groups, votes and planes as in Python") {
    const auto& xyz = scene();
    const auto want = expected();
    CHECK(algo::components(xyz, 0.3) == ints("components"));
    CHECK(algo::cluster_at(xyz, want["car_seed"].get<std::size_t>(), 0.3) == ints("cluster_at"));
    CHECK(algo::small_groups(xyz, 0.3, 20) == ints("small_groups"));
    std::vector<std::uint16_t> cls;
    for (const auto v : ints("cls")) cls.push_back(static_cast<std::uint16_t>(v));
    const std::vector<std::uint16_t> priority = {10, 30, 80, 50, 40}, dominant = {80};
    const auto result = algo::vote(algo::point_keys(xyz, 0.5), cls, priority, dominant);
    CHECK(result.groups == ints("vote_groups"));
    const auto winner = ints("vote_winner");
    CHECK(std::equal(winner.begin(), winner.end(), result.winner.begin(), [](std::int64_t a, std::uint16_t b) { return a == b; }));
    const auto purity = load<double>("vote_purity");
    CHECK(result.purity == purity);
    CHECK(overlap(algo::plane_at(xyz, want["ground_seed"].get<std::size_t>(), 1.0, 0.05), ints("plane_at")) == 1.0);
}

TEST_CASE("surface bends, ground and the connected-object pick as in Python") {
    const auto& xyz = scene();
    const auto want = expected();
    const auto found = algo::normals(xyz);
    const auto bend = load<double>("bend");
    double worst = 0;
    for (std::size_t i = 0; i < bend.size(); ++i) worst = std::max(worst, std::abs(found.bend[i] - bend[i]));
    CHECK(worst < 1e-9);

    const auto height = algo::height_above_ground(xyz);
    const auto height_want = load<double>("height");
    std::size_t same_known = 0;
    double height_worst = 0;
    for (std::size_t i = 0; i < height.size(); ++i) {
        same_known += std::isfinite(height[i]) == std::isfinite(height_want[i]);
        if (std::isfinite(height[i]) && std::isfinite(height_want[i])) height_worst = std::max(height_worst, std::abs(height[i] - height_want[i]));
    }
    CHECK(same_known == height.size());
    CHECK(height_worst < 1e-9);
    const auto ground = algo::ground(xyz);
    const auto ground_want = ints("ground");
    CHECK(std::equal(ground_want.begin(), ground_want.end(), ground.begin(), [](std::int64_t a, bool b) { return (a != 0) == b; }));

    CHECK(algo::connected(xyz, want["car_seed"].get<std::size_t>(), 0.3) == ints("connected_plain"));
    CHECK(overlap(algo::connected(xyz, want["car_seed"].get<std::size_t>(), 0.3, 30.0, 5.0 / 3.0), ints("connected")) == 1.0);
    CHECK(overlap(algo::connected(xyz, want["person_seed"].get<std::size_t>(), 0.3, 30.0, 5.0 / 3.0), ints("connected_person")) == 1.0);

    for (const std::string name : {"smart", "smart_person", "smart_pole"}) {
        INFO(name);
        const auto near = ints(name + "_near");
        const auto local = algo::gather(xyz, near);
        algo::SmartSettings settings;
        settings.gap = 0.3;
        std::vector<std::int64_t> picked;
        for (const auto i : algo::smart_pick_object(local, want[name + "_seed"].get<std::size_t>(), settings))
            picked.push_back(near[static_cast<std::size_t>(i)]);
        CHECK(overlap(picked, ints(name + "_picked")) == 1.0);
    }
}

TEST_CASE("boxes fitted as in Python") {
    const auto& xyz = scene();
    const auto inst = ints("inst");
    const auto want = expected()["boxes"];
    auto same = [](const algo::FittedBox& box, const json& expect, bool robust) {
        for (int a = 0; a < 3; ++a) {
            CHECK(std::abs(box.center[a] - expect["center"][a].get<double>()) < 1e-9);
            CHECK(std::abs(box.size[a] - expect["size"][a].get<double>()) < 1e-9);
        }
        // the principal axis may point either way: the same box turned half round
        const double turn = std::remainder(box.yaw - expect["yaw"].get<double>(), robust ? 2 * M_PI : M_PI);
        CHECK(std::abs(turn) < 1e-9);
        CHECK(box.points == expect["points"].get<std::size_t>());
        CHECK(box.stray == expect.value("stray", std::size_t(0)));
    };
    for (const auto& [number, expect] : want.items()) {
        INFO("object " << number);
        std::vector<double> members;
        if (number == "messy") {
            members = load<double>("messy");
            const auto body = algo::body(members, 0.2);
            const auto body_want = ints("messy_body");
            CHECK(std::equal(body_want.begin(), body_want.end(), body.begin(), [](std::int64_t a, bool b) { return (a != 0) == b; }));
        } else {
            for (std::size_t p = 0; p < inst.size(); ++p)
                if (inst[p] == std::stoll(number)) members.insert(members.end(), {xyz[3 * p], xyz[3 * p + 1], xyz[3 * p + 2]});
        }
        std::vector<double> flat;
        for (std::size_t p = 0; p < members.size() / 3; ++p) flat.push_back(members[3 * p]), flat.push_back(members[3 * p + 1]);
        CHECK(std::abs(algo::heading(flat) - expect["heading"].get<double>()) < 1e-12);
        same(algo::fit(members, 0.2), expect["robust"], true);
        same(algo::fit(members), expect["plain"], false);
    }
}

TEST_CASE("the k-d tree books its memory") {
    const auto& xyz = scene();
    const auto before = memory::Ledger::instance().used(memory::Category::Index);
    {
        const spatial::KdTree tree(xyz);
        CHECK(memory::Ledger::instance().used(memory::Category::Index) > before);
        std::uint32_t index[3];
        double distance[3];
        CHECK(tree.nearest(&xyz[0], 3, index, distance) == 3);
        CHECK(index[0] == 0);
        CHECK(distance[0] == 0.0);
        CHECK(tree.within(&xyz[0], 0.0).size() >= 1);
    }
    CHECK(memory::Ledger::instance().used(memory::Category::Index) == before);
}
