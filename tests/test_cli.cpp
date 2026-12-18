// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The command line without a window against tests/golden/cli: what the Python version prints for the same calls, and
// the MD5 sums of the files it writes.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <sstream>

#include "mapbarber/cli/commandline.hpp"
#include "mapbarber/io/md5.hpp"
#include "mapbarber/io/zip.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {
const fs::path kGolden = MAPBARBER_GOLDEN_DIR;

std::string replaced(std::string text, const std::string& what, const std::string& with) {
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size())) text.replace(at, what.size(), with);
    return text;
}
std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
const char* type_name(io::Scalar type) {
    static const std::pair<io::Scalar, const char*> names[] = {{io::Scalar::I1, "int8"}, {io::Scalar::U1, "uint8"}, {io::Scalar::I2, "int16"}, {io::Scalar::U2, "uint16"},
                                                              {io::Scalar::I4, "int32"}, {io::Scalar::U4, "uint32"}, {io::Scalar::I8, "int64"}, {io::Scalar::U8, "uint64"},
                                                              {io::Scalar::F4, "float32"}, {io::Scalar::F8, "float64"}};
    for (const auto& [t, name] : names)
        if (t == type) return name;
    return "?";
}
}  // namespace

TEST_CASE("the command line prints and writes what the Python version does") {
    std::ifstream in(kGolden / "cli" / "expected.json");
    const auto all = json::parse(in);
    const fs::path out_folder = fs::temp_directory_path() / "mapbarber_cli_test";
    fs::remove_all(out_folder);
    fs::create_directories(out_folder);
    const auto shortened = [&](const std::string& text) { return replaced(replaced(text, out_folder.string(), "<out>"), kGolden.string(), "<golden>"); };
    for (const auto& call : all["calls"]) {
        std::vector<std::string> arguments;
        std::string shown;
        for (std::size_t k = 0; k < call["call"].size(); ++k) {
            std::string word = call["call"][k].get<std::string>();
            shown += (shown.empty() ? "" : " ") + word;
            if (all["inputs"].contains(word)) word = (kGolden / all["inputs"][word].get<std::string>()).string();
            else if (k && call["call"][k - 1] == "-o") word = (out_folder / word).string();
            arguments.push_back(word);
        }
        INFO(shown);
        std::ostringstream out, err;
        const int code = cli::run(arguments, out, err, all["version"].get<std::string>());
        CHECK(code == call["code"].get<int>());
        CHECK(shortened(out.str()) == call["stdout"].get<std::string>());
        const std::string said = shortened(err.str()), want = call["stderr"].get<std::string>();
        if (code == 2) {
            CHECK(said == "mapbarber: error: " + want + "\n");
        } else if (want.rfind("mapbarber: cannot open ", 0) == 0) {  // the reason is worded by whoever read the file
            const std::string start = want.substr(0, want.find(": ", 23) + 2);
            CHECK(said.rfind(start, 0) == 0);
        } else if (want.rfind("mapbarber: cannot write image", 0) == 0) {
            CHECK(said.rfind("mapbarber: ", 0) == 0);
        } else {
            CHECK(said == want);
        }
        for (const auto& [name, sum] : call["files"].items()) {
            INFO(name);
            const fs::path file = out_folder / name;
            REQUIRE(fs::is_regular_file(file));
            if (sum.is_string()) {
                CHECK(io::md5_hex(bytes_of(file)) == sum.get<std::string>());
                continue;
            }
            for (const auto& [array, described] : sum.items()) {  // an archive: type, shape and bytes of each array
                const auto read = io::read_npz(file, array);
                CHECK(std::string(type_name(read.type)) == described[0].get<std::string>());
                CHECK(read.shape == described[1].get<std::vector<std::size_t>>());
                CHECK(io::md5_hex(std::string(reinterpret_cast<const char*>(read.data.data()), read.data.size())) == described[2].get<std::string>());
            }
        }
        if (call["files"].empty() && call["code"].get<int>() != 0)
            for (std::size_t k = 1; k < arguments.size(); ++k)
                if (call["call"][k - 1] == "-o") CHECK_FALSE(fs::exists(arguments[k]));  // nothing half written
    }
    fs::remove_all(out_folder);
}

TEST_CASE("the command line: what asks for it, and wrong arguments") {
    CHECK(cli::headless({"map.bt", "--info"}));
    CHECK(cli::headless({"map.bt", "-o", "out.bt"}));
    CHECK(cli::headless({"--output=out.bt", "map.bt"}));
    CHECK(cli::headless({"--version"}));
    CHECK(cli::headless({"map.bt", "--remove-islands", "3"}));
    CHECK_FALSE(cli::headless({"map.bt"}));
    CHECK_FALSE(cli::headless({"map.bt", "--frames", "0-3", "--language", "ko"}));
    CHECK_FALSE(cli::headless({}));
    std::ostringstream out, err;
    CHECK(cli::run({"map.bt", "--info", "--nonsense"}, out, err, "1") == 2);
    CHECK(cli::run({"map.bt", "-o"}, out, err, "1") == 2);
    CHECK(cli::run({"map.bt", "-o", "x.bt", "--remove-islands", "many"}, out, err, "1") == 2);
    CHECK(cli::run({"map.bt", "-o", "x.yaml", "--z-band", "1"}, out, err, "1") == 2);
    CHECK(out.str().empty());
    // the spacing of points on a grid is found; anything else gets the default
    std::vector<double> grid;
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) grid.insert(grid.end(), {0.2 * i, 0.2 * j, 1.0});
    CHECK(cli::estimate_resolution(grid) == 0.2);
    CHECK(cli::estimate_resolution({0.0, 0.0, 0.0}) == 0.05);
    CHECK(cli::estimate_resolution({0.0, 0.0, 0.0, 0.0001234, 1.0, 5000.0}) == 0.05);  // finer than a millimetre: not a grid
}
