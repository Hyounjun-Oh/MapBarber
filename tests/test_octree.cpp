// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// OctoMap files through liboctomap against tests/golden/octree, made by the Python version's own octree code.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <octomap/ColorOcTree.h>
#include <octomap/OcTree.h>

#include "mapbarber/io/md5.hpp"
#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/zip.hpp"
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

TEST_CASE("octrees written after an edit are the Python version's to the byte, and liboctomap reads them") {
    std::ifstream in(fs::path(MAPBARBER_GOLDEN_DIR) / "voxels" / "expected.json");
    const json all = json::parse(in);
    const fs::path folder = fs::temp_directory_path() / "mapbarber_octree_edited";
    fs::create_directories(folder);
    for (const auto& [name, want] : all["files"].items()) {  // <source>.<same|edited>.<bt|ot>
        INFO(name);
        const std::string source = name.substr(0, name.find('.') + 3), ending = name.substr(name.size() - 2);
        const auto file = maps::read_octree(kOctree / "inputs" / source);
        std::vector<std::int64_t> keys(file.occupied.begin(), file.occupied.end());
        if (name.find(".edited.") != std::string::npos) {
            const auto edited = io::read_npz(fs::path(MAPBARBER_GOLDEN_DIR) / "voxels" / "arrays.npz", source + ".edited");
            keys.resize(edited.count());
            std::memcpy(keys.data(), edited.data.data(), keys.size() * 8);
        }
        const fs::path path = folder / name;
        (ending == "bt" ? maps::write_bt : maps::write_ot)(path, keys, file.resolution, &file.leaves);
        const std::string bytes = bytes_of(path);
        CHECK(bytes.size() == want["bytes"].get<std::size_t>());
        CHECK(io::md5_hex(bytes) == want["md5"].get<std::string>());
        // the library OctoMap files are made for finds the same cells in it
        std::vector<std::int64_t> seen;
        const auto collect = [&](const auto& tree) {
            for (auto it = tree.begin_leafs(), end = tree.end_leafs(); it != end; ++it) {
                if (it->getLogOdds() <= 0.0f) continue;
                const auto corner = it.getIndexKey();
                const unsigned span = 1u << (tree.getTreeDepth() - it.getDepth());
                for (unsigned x = 0; x < span; ++x)
                    for (unsigned y = 0; y < span; ++y)
                        for (unsigned z = 0; z < span; ++z) seen.push_back((std::int64_t(corner[0] + x) << 32) | (std::int64_t(corner[1] + y) << 16) | std::int64_t(corner[2] + z));
            }
        };
        std::ifstream again(path, std::ios::binary);
        if (ending == "bt") {
            octomap::OcTree tree(0.1);
            REQUIRE(tree.readBinary(again));
            collect(tree);
        } else {
            std::unique_ptr<octomap::AbstractOcTree> tree(octomap::AbstractOcTree::read(again));
            REQUIRE(tree);
            if (auto* plain = dynamic_cast<octomap::OcTree*>(tree.get())) collect(*plain);
            else collect(dynamic_cast<octomap::ColorOcTree&>(*tree));
        }
        std::sort(seen.begin(), seen.end());
        CHECK(seen.size() == keys.size());
        const bool same = seen == keys;
        CHECK(same);
    }
    fs::remove_all(folder);
}

TEST_CASE("damaged octree files are refused, wherever they end") {
    const std::string whole = bytes_of(kOctree / "inputs" / "office_color.ot");
    const fs::path path = fs::temp_directory_path() / "mapbarber_cut.ot";
    const std::size_t head = whole.find("data\n") + 5;
    for (const std::size_t end : {std::size_t{0}, std::size_t{10}, head - 3, head + 4, head + 8, head + 801, whole.size() / 2, whole.size() - 8}) {
        INFO(end);
        std::ofstream(path, std::ios::binary) << whole.substr(0, end);
        if (end == head + 4) CHECK(maps::read_octree(path).occupied.empty());  // not one whole node: an empty map, as in Python
        else CHECK_THROWS(maps::read_octree(path));
    }
    std::ofstream(path, std::ios::binary) << whole << whole.substr(head, 800);
    CHECK_THROWS(maps::read_octree(path));  // more nodes than the tree has
    fs::remove(path);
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
