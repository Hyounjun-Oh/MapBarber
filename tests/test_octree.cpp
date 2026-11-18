// OctoMap files through liboctomap against tests/golden/octree, made by the Python version's own octree code.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/io/npy.hpp"
#include "mapbarber/maps/octree_io.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using nlohmann::json;

namespace {
const fs::path kOctree = fs::path(MAPBARBER_GOLDEN_DIR) / "octree";

json expected() {
    std::ifstream in(kOctree / "expected.json");
    return json::parse(in);
}

std::vector<std::int64_t> keys_of(const fs::path& path) {
    const auto array = io::read_npy(path);
    REQUIRE(array.type == io::Scalar::I8);
    std::vector<std::int64_t> keys(array.count());
    std::memcpy(keys.data(), array.data.data(), keys.size() * 8);
    return keys;
}

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
}  // namespace

TEST_CASE("octree files give the cells Python reads") {
    const auto all = expected();
    for (const auto& [name, want] : all["read"].items()) {
        INFO(name);
        const fs::path path = kOctree / "inputs" / name;
        if (want.contains("error")) {
            CHECK_THROWS_AS(maps::read_octree(path), std::runtime_error);
            continue;
        }
        const auto file = maps::read_octree(path);
        CHECK(file.resolution == want["resolution"].get<double>());
        CHECK(file.tree_id == want["tree_id"].get<std::string>());
        CHECK(file.free_cells == want["free_cells"].get<std::uint64_t>());
        const auto keys = keys_of(kOctree / "outputs" / (name + ".keys.npy"));
        REQUIRE(file.occupied.size() == keys.size());
        CHECK(std::equal(keys.begin(), keys.end(), file.occupied.begin()));
    }
}

TEST_CASE("binary octrees written from cells read back to the same cells") {
    const auto all = expected();
    const auto folder = fs::temp_directory_path() / "mapbarber_octree_test";
    fs::create_directories(folder);
    for (const auto& [name, want] : all["write"].items()) {
        INFO(name);
        const auto keys = keys_of(kOctree / "outputs" / (name + ".keys.npy"));
        const fs::path target = folder / name;
        maps::write_bt(target, keys, want["resolution"].get<double>());
        const auto again = maps::read_octree(target);
        REQUIRE(again.occupied.size() == keys.size());
        CHECK(std::equal(keys.begin(), keys.end(), again.occupied.begin()));
        CHECK(again.resolution == want["resolution"].get<double>());
        // Python's encoder and liboctomap's should agree to the byte (same tree, same pruning).
        CHECK(bytes_of(target) == bytes_of(kOctree / "outputs" / name));
    }
    fs::remove_all(folder);
}
