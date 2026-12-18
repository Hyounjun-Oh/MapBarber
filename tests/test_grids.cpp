// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// 2D occupancy grids against tests/golden/grids: reading and writing of map_server pairs, every editing operation, and
// the ways between grids and voxel maps, all made by the Python version's own functions.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/io/zip.hpp"
#include "mapbarber/maps/grid_map.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/session/voxel_editor.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using maps::GridCell;
using maps::GridMap;
using nlohmann::json;

namespace {
const fs::path kGrids = fs::path(MAPBARBER_GOLDEN_DIR) / "grids";

json expected() {
    std::ifstream in(kGrids / "expected.json");
    return json::parse(in);
}
template <typename T>
std::vector<T> array(const std::string& name) {
    const auto read = io::read_npz(kGrids / "arrays.npz", name);
    REQUIRE(io::size_of(read.type) == sizeof(T));
    std::vector<T> out(read.count());
    if (!out.empty()) std::memcpy(out.data(), read.data.data(), out.size() * sizeof(T));
    return out;
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool same(const GridMap& map, const std::string& name) {
    const auto want = array<std::uint8_t>(name);
    std::array<std::size_t, 3> counts{};
    for (const auto state : want) ++counts[state];
    return map.cells().size() == want.size() && std::equal(want.begin(), want.end(), map.cells().begin()) && counts == map.counts();
}
fs::path fresh_folder(const char* name) {
    const fs::path out = fs::temp_directory_path() / name;
    fs::remove_all(out), fs::create_directories(out);
    return out;
}
}  // namespace

TEST_CASE("grid maps read as in Python, are written back with every grey they had, and broken ones are refused") {
    const json all = expected();
    const fs::path folder = fresh_folder("mapbarber_grids_read");
    for (const auto& [name, want] : all["read"].items()) {
        INFO(name);
        const auto map = GridMap::load(kGrids / "inputs" / name);
        CHECK(same(*map, "read." + name));
        CHECK(map->resolution() == want["resolution"].get<double>());
        for (std::size_t a = 0; a < 3; ++a) CHECK(map->origin()[a] == want["origin"][a].get<double>());
        CHECK_FALSE(map->dirty());
        const std::string again = fs::path(name).stem().string() + "_again";
        map->save(folder / (again + ".yaml"));
        const bool picture = bytes_of(folder / (again + ".pgm")) == bytes_of(kGrids / "saved" / (again + ".pgm"));
        CHECK(picture);
        CHECK(bytes_of(folder / (again + ".yaml")) == bytes_of(kGrids / "saved" / (again + ".yaml")));
    }
    for (const auto& name : all["bad"]) {
        INFO(name);
        CHECK_THROWS_AS(GridMap::load(kGrids / "inputs" / name.get<std::string>()), std::runtime_error);
    }
    CHECK_THROWS(GridMap::load(folder / "nowhere.yaml"));
    const auto map = GridMap::load(kGrids / "inputs" / "office.yaml");
    CHECK_THROWS(map->save(folder / "missing" / "map.yaml"));  // and nothing is left lying about
    CHECK_THROWS(map->save(folder / "picture.png"));           // the core alone knows PGM only
    CHECK_FALSE(fs::exists(folder / "picture.yaml"));
    fs::remove_all(folder);
}

TEST_CASE("every grid operation gives Python's cells, back and forth") {
    const auto held = memory::Ledger::instance().total();
    const fs::path folder = fresh_folder("mapbarber_grids_edit");
    {
        const json all = expected();
        std::unique_ptr<GridMap> map;
        std::string open;
        const auto finish = [&] {
            if (!map) return;
            const std::string name = fs::path(open).stem().string() + "_edited";
            map->save(folder / (name + ".yaml"));
            CHECK_FALSE(map->dirty());
            const bool picture = bytes_of(folder / (name + ".pgm")) == bytes_of(kGrids / "saved" / (name + ".pgm"));
            CHECK(picture);
            CHECK(bytes_of(folder / (name + ".yaml")) == bytes_of(kGrids / "saved" / (name + ".yaml")));
            while (map->undo()) {}
            CHECK(same(*map, "read." + open));
            CHECK(map->dirty());
            while (map->redo()) {}
            CHECK_FALSE(map->dirty());
        };
        for (std::size_t number = 0; number < all["steps"].size(); ++number) {
            const auto& want = all["steps"][number];
            const auto& how = want["with"];
            const std::string what = want["do"].get<std::string>();
            INFO("step " << number << ": " << want["map"] << " " << what << " " << how.dump());
            if (want["map"] != open) finish(), open = want["map"].get<std::string>(), map = GridMap::load(kGrids / "inputs" / open);
            const auto& args = how.contains("args") ? how["args"] : json::array();
            const auto cell = [&](std::size_t k) { return GridCell{args[k][0].get<std::int64_t>(), args[k][1].get<std::int64_t>()}; };
            const auto state = [&](std::size_t k) { return args[k].get<std::uint8_t>(); };
            std::optional<std::size_t> changed;
            if (what == "stamp") changed = map->stamp({args[0].get<std::int64_t>(), args[1].get<std::int64_t>()}, args[2].get<int>(), state(3));
            else if (what == "line") changed = map->line(cell(0), cell(1), args[2].get<int>(), state(3));
            else if (what == "rectangle") changed = map->rectangle(cell(0), cell(1), state(2));
            else if (what == "flood") changed = map->flood({args[0].get<std::int64_t>(), args[1].get<std::int64_t>()}, state(2));
            else if (what == "clear_speckles") {
                const auto [cells, groups] = map->clear_speckles(args[0].get<std::size_t>());
                CHECK((cells == want["answer"][0].get<std::size_t>() && groups == want["answer"][1].get<std::size_t>()));
                changed = cells;
            } else if (what == "trim") CHECK(map->trim() == want["answer"].get<bool>());
            else if (what == "info") map->set_place(how["resolution"].get<double>(), {how["origin"][0].get<double>(), how["origin"][1].get<double>(), how["origin"][2].get<double>()});
            else if (what == "undo") CHECK(map->undo());
            else {
                REQUIRE(what == "redo");
                CHECK(map->redo());
            }
            if (changed) CHECK(*changed == want["changed"].get<std::size_t>());
            CHECK(same(*map, std::to_string(number) + ".cells"));
            CHECK(map->resolution() == want["resolution"].get<double>());
            for (std::size_t a = 0; a < 3; ++a) CHECK(map->origin()[a] == want["origin"][a].get<double>());
            CHECK(map->dirty() == want["dirty"].get<bool>());
        }
        finish();
        for (const auto& [start, end, want] : all["angles"].get<std::vector<std::tuple<GridCell, GridCell, GridCell>>>()) CHECK(maps::snap_angle(start, end) == want);
        for (const auto& [start, end, square, centred, want] : all["shapes"].get<std::vector<std::tuple<GridCell, GridCell, bool, bool, std::array<GridCell, 2>>>>())
            CHECK(maps::shape_corners(start, end, square, centred) == want);
        const auto turned = GridMap::load(kGrids / "inputs" / "turned.yaml");
        for (const auto& place : all["places"]) {
            const auto at = turned->world(place[0].get<double>(), place[1].get<double>());
            CHECK((std::abs(at[0] - place[2][0].get<double>()) < 1e-12 && std::abs(at[1] - place[2][1].get<double>()) < 1e-12));
            CHECK(turned->cell_at(at[0], at[1]) == GridCell{place[3][0].get<std::int64_t>(), place[3][1].get<std::int64_t>()});
        }
    }
    fs::remove_all(folder);
    CHECK(memory::Ledger::instance().total() == held);
}

TEST_CASE("a stroke on a grid is one step, large changes cost little to undo, and the journal keeps its limit") {
    GridMap map(3000, 4000, 0.05);
    {
        const GridMap::Step stroke(map);
        for (int k = 0; k < 400; ++k) map.line({100 + k, 100}, {100 + k + 1, 130 + k}, 9, k % 2 ? maps::kOccupied : maps::kFree);
    }
    const auto counts = map.counts();
    CHECK(counts[maps::kOccupied] > 1000);
    CHECK(map.undo());
    CHECK(map.counts()[maps::kUnknown] == 12'000'000);
    CHECK_FALSE(map.can_undo());
    CHECK(map.redo());
    CHECK(map.counts() == counts);
    CHECK(map.undo());
    CHECK(map.flood({0, 0}, maps::kFree) == 12'000'000);
    CHECK(memory::Ledger::instance().used(memory::Category::Undo) < 200);  // one run, not twelve million cells
    CHECK(map.undo());
    map.set_undo_limit(4000);
    for (int k = 0; k < 40; ++k) map.stamp({50 + 20 * k, 50}, 15, maps::kOccupied);  // 15 runs each
    CHECK(memory::Ledger::instance().used(memory::Category::Undo) <= 4000);
    std::size_t steps = 0;
    while (map.undo()) ++steps;
    CHECK((steps > 5 && steps < 40));
    CHECK_THROWS(GridMap(0, 5, 0.05));
    CHECK_THROWS(GridMap(5, 5, 0.0));
}

TEST_CASE("walls from cells, and a floor plan from a labeled voxel map, as in Python") {
    for (const char* name : {"office.yaml", "turned.yaml"}) {
        INFO(name);
        const bool walls = algo::grid_to_voxels(GridMap::load(kGrids / "inputs" / name)->copy(), 0.42) == array<std::int64_t>(std::string("walls.") + name);
        CHECK(walls);
    }
    labels::ClassList classes("blank");
    classes.set(1, "floor", std::nullopt, labels::Role::Free), classes.set(3, "noise", std::nullopt, labels::Role::Ignore);
    const auto keys = array<std::int64_t>("plan.keys");
    const session::VoxelEditor map(keys, 0.05, maps::VoxelLabels(keys, array<std::uint16_t>("plan.cls")), classes);
    const json all = expected();
    for (std::size_t k = 0; k < all["plans"].size(); ++k) {
        const auto& want = all["plans"][k];
        const auto plan = map.plan(want["low"].get<double>(), want["high"].get<double>(), want["empty"].get<std::uint8_t>());
        const bool cells = plan.cells == array<std::uint8_t>("plan." + std::to_string(k));
        CHECK(cells);
        CHECK((plan.origin[0] == want["origin"][0].get<double>() && plan.origin[1] == want["origin"][1].get<double>() && plan.resolution == want["resolution"].get<double>()));
        const GridMap grid(plan);
        CHECK(grid.dirty());  // never saved
        CHECK(grid.counts()[maps::kFree] > 1000);
    }
}

TEST_CASE("a copy of a grid leaves the map as it is, and another map is taken over as one step") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_grid_copy";
    fs::remove_all(folder);
    fs::create_directories(folder);
    for (const char* name : {"office.yaml", "office.pgm"}) fs::copy_file(fs::path(MAPBARBER_GOLDEN_DIR) / "grids" / "inputs" / name, folder / name);
    auto map = GridMap::load(folder / "office.yaml");
    const std::vector<std::uint8_t> before(map->cells().begin(), map->cells().end());
    map->rectangle({2, 2}, {20, 30}, maps::kOccupied);
    REQUIRE(map->dirty());
    const std::vector<std::uint8_t> edited(map->cells().begin(), map->cells().end());
    fs::create_directories(folder / "copy");
    map->write_copy(folder / "copy" / "map.yaml");
    CHECK(map->dirty());                                   // the copy is not a save
    CHECK(map->path() == folder / "office.yaml");
    {
        const auto same = GridMap::load(folder / "office.yaml");  // the file itself is untouched
        CHECK(std::vector<std::uint8_t>(same->cells().begin(), same->cells().end()) == before);
    }
    // "crash": the file is opened again and takes the copy over
    auto again = GridMap::load(folder / "office.yaml");
    again->trim();                                         // another shape than the copy has
    const auto shape = std::pair(again->rows(), again->columns());
    again->take(*GridMap::load(folder / "copy" / "map.yaml"));
    CHECK(std::vector<std::uint8_t>(again->cells().begin(), again->cells().end()) == edited);
    CHECK((again->rows() == map->rows() && again->columns() == map->columns()));
    CHECK(again->counts() == map->counts());
    CHECK(again->dirty());
    CHECK(again->path() == folder / "office.yaml");
    REQUIRE(again->undo());
    CHECK(std::pair(again->rows(), again->columns()) == shape);
    REQUIRE(again->redo());
    CHECK(std::vector<std::uint8_t>(again->cells().begin(), again->cells().end()) == edited);
    fs::remove_all(folder);
}
