// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The C++ readers and writers against tests/golden/formats, made by the Python version (tools/make_goldens.py):
// the same values must come out of every input, and the same bytes out of every writer.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>

#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/label_io.hpp"
#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/zip.hpp"

namespace fs = std::filesystem;
using namespace mapbarber::io;
using nlohmann::json;

namespace {
const fs::path kGolden = fs::path(MAPBARBER_GOLDEN_DIR) / "formats";

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

json expected() {
    std::ifstream in(kGolden / "expected.json");
    return json::parse(in);
}

fs::path scratch() {
    auto folder = fs::temp_directory_path() / "mapbarber_formats_test";
    fs::create_directories(folder);
    return folder;
}

std::string stem_of(const std::string& name) {
    std::string out = name;
    for (char& c : out)
        if (c == '.') c = '_';
    return out;
}
}  // namespace

TEST_CASE("every golden point file reads as in Python") {
    const auto all = expected();
    for (const auto& [name, info] : all["clouds"].items()) {
        INFO(name);
        const RecordTable table = read_cloud(kGolden / "inputs" / name);
        const auto& xyz = info["xyz"];
        REQUIRE(table.size() == xyz.size());
        for (std::size_t r = 0; r < table.size(); ++r)
            for (int axis = 0; axis < 3; ++axis) {
                INFO("row " << r << " axis " << axis);
                CHECK(table.coordinate(r, axis) == xyz[r][axis].get<double>());
            }
        if (info["fields"].is_null()) {
            CHECK(table.synthetic);
            continue;
        }
        CHECK_FALSE(table.synthetic);
        REQUIRE(table.fields().size() == info["fields"].size());
        for (std::size_t f = 0; f < table.fields().size(); ++f) {
            const auto& field = table.fields()[f];
            CHECK(field.name == info["fields"][f][0].get<std::string>());
            CHECK(std::string(numpy_code(field.type)) == info["fields"][f][1].get<std::string>());
            CHECK(field.count == info["fields"][f][2].get<std::uint32_t>());
        }
        for (std::size_t r = 0; r < table.size(); ++r) {
            std::size_t column = 0;
            for (const auto& field : table.fields())
                for (std::uint32_t k = 0; k < field.count; ++k) {
                    INFO("row " << r << " field " << field.name << "[" << k << "]");
                    CHECK(table.get(r, field, k) == info["rows"][r][column++].get<double>());
                }
        }
        if (info["pcd"].is_null()) {
            CHECK_FALSE(table.pcd.has_value());
        } else {
            REQUIRE(table.pcd.has_value());
            CHECK(table.pcd->viewpoint == info["pcd"]["viewpoint"].get<std::string>());
            CHECK(table.pcd->width == info["pcd"]["width"].get<std::size_t>());
            CHECK(table.pcd->height == info["pcd"]["height"].get<std::size_t>());
        }
        if (info["ply"].is_null()) {
            CHECK_FALSE(table.ply_elements.has_value());
        } else {
            REQUIRE(table.ply_elements.has_value());
            CHECK(*table.ply_elements == info["ply"].get<std::vector<std::string>>());
        }
    }
}

TEST_CASE("every writer gives Python's bytes") {
    const auto all = expected();
    const auto folder = scratch();
    std::size_t compared = 0;
    for (const auto& [name, info] : all["clouds"].items()) {
        const RecordTable table = read_cloud(kGolden / "inputs" / name);
        for (const auto& [ext, output] : info["outputs"].items()) {
            INFO(name << " -> " << ext);
            const auto target = folder / (stem_of(name) + ext);
            if (output.is_object()) {  // Python refused: C++ must refuse too
                CHECK_THROWS(save_cloud(target, table));
                continue;
            }
            save_cloud(target, table);
            CHECK(bytes_of(target) == bytes_of(kGolden / "outputs" / output.get<std::string>()));
            CHECK_FALSE(fs::exists(partial(target)));
            ++compared;
        }
        INFO(name << " with labels");
        std::vector<std::uint16_t> cls(table.size());
        std::vector<std::uint32_t> inst(table.size());
        for (std::size_t i = 0; i < table.size(); ++i) {
            cls[i] = static_cast<std::uint16_t>(i % 7 * 3);
            inst[i] = static_cast<std::uint32_t>(i % 3);
        }
        const auto target = folder / info["labeled"].get<std::string>();
        save_cloud(target, with_labels(table, cls, inst));
        CHECK(bytes_of(target) == bytes_of(kGolden / "outputs" / info["labeled"].get<std::string>()));
        ++compared;
    }
    CHECK(compared == 16 * 7);
    fs::remove_all(folder);
}

TEST_CASE("label files read and write as in Python") {
    const auto all = expected();
    const auto folder = scratch();
    for (const auto& [name, info] : all["labels"].items()) {
        INFO(name);
        const auto labels = read_label_file(kGolden / "inputs" / name);
        REQUIRE(labels.cls.size() == info["cls"].size());
        for (std::size_t i = 0; i < labels.cls.size(); ++i) {
            CHECK(labels.cls[i] == info["cls"][i].get<std::uint16_t>());
            CHECK(labels.inst[i] == info["inst"][i].get<std::uint32_t>());
        }
        if (name.ends_with(".label")) {
            write_label_file(folder / name, labels.cls.span(), labels.inst.span());
            CHECK(bytes_of(folder / name) == bytes_of(kGolden / "outputs" / name));
        }
        CHECK_THROWS_AS(read_label_file(kGolden / "inputs" / name, labels.cls.size() + 1), std::runtime_error);
    }
    fs::remove_all(folder);
}

TEST_CASE("a failed save leaves the old file alone") {
    const auto folder = scratch();
    const auto target = folder / "keep.label";
    write_label_file(target, std::vector<std::uint16_t>{1, 2, 3});
    const auto before = bytes_of(target);
    CHECK_THROWS(write_replacing(target, [](std::ostream& out) {
        out << "half";
        throw std::runtime_error("disk full");
    }));
    CHECK(bytes_of(target) == before);
    CHECK_FALSE(fs::exists(partial(target)));
    CHECK(partial(folder / "a.labels.npz").filename() == ".a.labels.part.npz");
    fs::remove_all(folder);
}

TEST_CASE("broken files are refused with a reason") {
    const auto folder = scratch();
    auto write = [&](const char* name, const std::string& data) {
        std::ofstream(folder / name, std::ios::binary) << data;
        return folder / name;
    };
    CHECK_THROWS_AS(read_cloud(write("nodata.pcd", "VERSION 0.7\nFIELDS x y z\n")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("noz.pcd", "FIELDS x y\nSIZE 4 4\nTYPE F F\nPOINTS 1\nDATA ascii\n1 2\n")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("short.pcd", "FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nPOINTS 9\nDATA binary\n123")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("packed.pcd", "FIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nPOINTS 1\nDATA binary_compressed\n")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("twice.pcd", "FIELDS x y z x\nSIZE 4 4 4 4\nTYPE F F F F\nPOINTS 0\nDATA binary\n")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("list.ply", "ply\nformat ascii 1.0\nelement vertex 1\nproperty list uchar int x\nend_header\n")), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("odd.bin", std::string(6, '\0'))), std::runtime_error);
    CHECK_THROWS_AS(read_cloud(write("nan.xyz", "nan nan nan\n")), std::runtime_error);
    fs::remove_all(folder);
}

TEST_CASE("NumPy arrays with more than three columns keep their rows together") {
    const fs::path path = fs::temp_directory_path() / "mapbarber_columns.npy";
    const std::vector<float> rows = {1, 2, 3, 0.1f, 4, 5, 6, 0.2f, 7, 8, 9, 0.3f};  // 3 x 4: also divisible by three
    const auto give = [&](std::vector<std::size_t> shape, Scalar type, const void* values) {
        std::ofstream out(path, std::ios::binary);
        write_npy(out, shape, type, values);
    };
    give({3, 4}, Scalar::F4, rows.data());
    const auto table = read_cloud(path);
    REQUIRE(table.size() == 3);
    REQUIRE(table.has("intensity"));
    CHECK((table.coordinate(1, 0) == 4 && table.coordinate(1, 2) == 6 && table.coordinate(2, 1) == 8));
    CHECK(static_cast<float>(table.get(2, *table.find("intensity"))) == 0.3f);
    const std::vector<double> wide = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    give({1, 2, 6}, Scalar::F8, wide.data());  // an organised cloud: the last axis is what a point has
    const auto more = read_cloud(path);
    CHECK((more.size() == 2 && more.coordinate(1, 0) == 7 && more.has("column_6")));
    give({12}, Scalar::F8, wide.data());  // one long row, as before
    CHECK(read_cloud(path).size() == 4);
    give({6, 2}, Scalar::F8, wide.data());
    CHECK_THROWS(read_cloud(path));
    fs::remove(path);
}

TEST_CASE(".npz point archives: the array Python takes, and what saving one writes") {
    const fs::path folder = fs::path(MAPBARBER_GOLDEN_DIR) / "npz";
    std::ifstream in(folder / "expected.json");
    const auto all = json::parse(in);
    const fs::path out = fs::temp_directory_path() / "mapbarber_npz_points";
    fs::create_directories(out);
    for (const auto& [name, info] : all.items()) {
        INFO(name);
        if (info.contains("error")) {
            CHECK_THROWS(read_cloud(folder / name));
            continue;
        }
        const auto table = read_cloud(folder / name);
        REQUIRE(table.size() == info["xyz"].size());
        for (std::size_t i = 0; i < table.size(); ++i)
            for (int a = 0; a < 3; ++a) CHECK(table.coordinate(i, a) == info["xyz"][i][a].get<double>());
        CHECK(table.synthetic == info["fields"].is_null());
        if (!info["fields"].is_null()) CHECK(table.fields().size() == info["fields"].size());
        save_cloud(out / "saved.npz", table);
        const auto mine = read_npz(out / "saved.npz", "points"), theirs = read_npz(folder / info["saved"].get<std::string>(), "points");
        CHECK(zip_names(out / "saved.npz") == zip_names(folder / info["saved"].get<std::string>()));
        CHECK((mine.type == theirs.type && mine.shape == theirs.shape && std::equal(mine.data.begin(), mine.data.end(), theirs.data.begin(), theirs.data.end())));
    }
    fs::remove_all(out);
}
