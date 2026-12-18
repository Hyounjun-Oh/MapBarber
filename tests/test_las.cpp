// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// LAS and LAZ against tests/golden/las: files laspy wrote in every point format, what the Python version reads from
// them and what it writes. Written files are compared by what they hold: the generating software and the date differ,
// and so do the bytes of a LAZ file between compressors; the points must be the same bytes.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/las.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {
const fs::path kLas = fs::path(MAPBARBER_GOLDEN_DIR) / "las";

json expected() {
    std::ifstream in(kLas / "expected.json");
    return json::parse(in);
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool is_laz(const fs::path& path) { return path.extension() == ".laz"; }

io::Scalar scalar_of(const std::string& name) {
    static const std::pair<const char*, io::Scalar> all[] = {{"i1", io::Scalar::I1}, {"u1", io::Scalar::U1}, {"i2", io::Scalar::I2}, {"u2", io::Scalar::U2},
                                                            {"i4", io::Scalar::I4}, {"u4", io::Scalar::U4}, {"i8", io::Scalar::I8}, {"u8", io::Scalar::U8},
                                                            {"f4", io::Scalar::F4}, {"f8", io::Scalar::F8}};
    for (const auto& [n, s] : all)
        if (name == n) return s;
    FAIL("unknown type " << name);
    return io::Scalar::F8;
}

// What a written file holds: its header but the generating software and the date (and, for LAZ, what compression
// changes: the offset to the points, the number of VLRs and the compression bits of the point format), its VLRs but
// LASzip's own and the min / max of extra bytes (laspy 2.7 writes wrong ones), and its point records.
void same_las(const fs::path& mine, const fs::path& theirs) {
    INFO(mine.filename().string() << " vs " << theirs.filename().string());
    auto a = io::read_las_parts(mine), b = io::read_las_parts(theirs);
    REQUIRE(a.header.size() == b.header.size());
    const bool zipped = is_laz(mine) || is_laz(theirs);
    for (std::size_t k = 0; k < a.header.size(); ++k) {
        if (k >= 58 && k < 94) continue;
        if (zipped && k >= 96 && k < 104) continue;
        const auto x = std::to_integer<int>(a.header[k]), y = std::to_integer<int>(b.header[k]);
        if (zipped && k == 104) {
            CHECK((x & 0x3F) == (y & 0x3F));
            continue;
        }
        INFO("header byte " << k);
        CHECK(x == y);
    }
    const auto kept = [](std::vector<io::LasParts::Vlr> vlrs) {
        std::erase_if(vlrs, [](const io::LasParts::Vlr& v) { return v.user == "laszip encoded"; });
        for (auto& v : vlrs)
            if (v.user == "LASF_Spec" && v.record == 4)
                for (std::size_t e = 0; e + 192 <= v.data.size(); e += 192) std::memset(v.data.data() + e + 64, 0, 48);
        return vlrs;
    };
    const auto va = kept(a.vlrs), vb = kept(b.vlrs);
    REQUIRE(va.size() == vb.size());
    for (std::size_t k = 0; k < va.size(); ++k) {
        CHECK(va[k].user == vb[k].user);
        CHECK(va[k].record == vb[k].record);
        CHECK(va[k].description == vb[k].description);
        CHECK(va[k].data == vb[k].data);
    }
    CHECK(a.format == b.format);
    CHECK(a.record_length == b.record_length);
    CHECK(a.count == b.count);
    CHECK(a.records == b.records);
}

void same_as_python(const io::RecordTable& table, const json& info) {
    const auto& fields = info["fields"];
    REQUIRE(table.fields().size() == fields.size());
    for (std::size_t f = 0; f < fields.size(); ++f) {
        CHECK(table.fields()[f].name == fields[f][0].get<std::string>());
        CHECK(table.fields()[f].type == scalar_of(fields[f][1].get<std::string>()));
    }
    REQUIRE(table.size() == info["rows"].size());
    for (std::size_t i = 0; i < table.size(); ++i) {
        std::size_t c = 0;
        for (const auto& field : table.fields())
            for (std::uint32_t item = 0; item < field.count; ++item, ++c) CHECK(table.get(i, field, item) == info["rows"][i][c].get<double>());
        for (int a = 0; a < 3; ++a) CHECK(table.coordinate(i, a) == info["xyz"][i][a].get<double>());
    }
}
}  // namespace

TEST_CASE("LAS and LAZ files read as in Python, in every point format") {
    const auto all = expected();  // kept: a loop over a part of a temporary would outlive it
    for (const auto& [name, info] : all["clouds"].items()) {
        INFO(name);
        const fs::path path = kLas / "inputs" / name;
        if (info.contains("error") || (is_laz(path) && !io::laz_supported())) {
            CHECK_THROWS(io::read_cloud(path));
            continue;
        }
        const auto table = io::read_cloud(path);
        same_as_python(table, info);
        REQUIRE(table.las.has_value());
        CHECK(table.las->version == info["las"]["version"].get<std::string>());
        CHECK(table.las->format == info["las"]["format"].get<int>());
        for (int a = 0; a < 3; ++a) {
            CHECK(table.las->scales[a] == info["las"]["scales"][a].get<double>());
            CHECK(table.las->offsets[a] == info["las"]["offsets"][a].get<double>());
        }
    }
}

TEST_CASE("LAS and LAZ files are written as Python writes them") {
    const fs::path folder = fs::temp_directory_path() / "mapbarber_las_test";
    fs::remove_all(folder);
    fs::create_directories(folder);
    const auto all = expected();
    for (const auto& [name, info] : all["clouds"].items()) {
        if (info.contains("error") || (is_laz(name) && !io::laz_supported())) continue;
        const auto table = io::read_cloud(kLas / "inputs" / name);
        for (const auto& [ext, output] : info["outputs"].items()) {
            INFO(name << " -> " << ext);
            const fs::path mine = folder / output.get<std::string>(), theirs = kLas / "outputs" / output.get<std::string>();
            if (ext == ".laz" && !io::laz_supported()) {
                CHECK_THROWS(io::save_cloud(mine, table));
                continue;
            }
            io::save_cloud(mine, table);
            if (ext == ".pcd") CHECK(bytes_of(mine) == bytes_of(theirs));
            else same_las(mine, theirs);
        }
    }
    // tables from other files: a labeled one whose label becomes the classification, and bare coordinates
    for (const auto& [name, made] : all["made"].items()) {
        INFO(name);
        const std::size_t n = made["xyz"].size();
        io::RecordTable table;
        if (made["fields"].is_null()) {
            table = io::coordinates_only(n);
            for (std::size_t i = 0; i < n; ++i)
                for (int a = 0; a < 3; ++a) table.set(i, table.fields()[static_cast<std::size_t>(a)], made["xyz"][i][a].get<double>());
        } else {
            std::vector<io::Field> fields;
            for (const auto& f : made["fields"]) fields.push_back({f[0].get<std::string>(), scalar_of(f[1].get<std::string>()), f[2].get<std::uint32_t>()});
            table = io::RecordTable(fields, n);
            for (std::size_t i = 0; i < n; ++i) {
                std::size_t c = 0;
                for (const auto& field : table.fields())
                    for (std::uint32_t item = 0; item < field.count; ++item, ++c) table.set(i, field, made["rows"][i][c].get<double>(), item);
            }
        }
        const fs::path mine = folder / name;
        if (is_laz(mine) && !io::laz_supported()) {
            CHECK_THROWS(io::save_cloud(mine, table));
            continue;
        }
        io::save_cloud(mine, table);
        same_las(mine, kLas / "outputs" / name);
    }
    fs::remove_all(folder);
}

TEST_CASE("labels that do not fit a LAS class become unclassified") {
    // as the Python version: point formats 0 to 5 hold classes 0 to 31, 6 to 10 hold 0 to 255
    const fs::path folder = fs::temp_directory_path() / "mapbarber_las_classes";
    fs::create_directories(folder);
    for (const char* name : {"f3.las", "f6.las"}) {
        INFO(name);
        const auto table = io::read_cloud(kLas / "inputs" / name);
        std::vector<std::uint16_t> cls(table.size(), 5);
        cls[1] = 40, cls[2] = 300;
        const auto labeled = io::with_labels(table, cls, {});
        io::save_cloud(folder / "out.las", labeled);
        const auto back = io::read_cloud(folder / "out.las");
        const auto& field = *back.find("classification");
        CHECK(back.get(0, field) == 5);
        CHECK(back.get(1, field) == (std::string(name) == "f3.las" ? 1 : 40));
        CHECK(back.get(2, field) == 1);
    }
    fs::remove_all(folder);
}
