// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/cli/commandline.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>

#include "mapbarber/algo/filters.hpp"
#include "mapbarber/algo/voxels.hpp"
#include "mapbarber/datasets/open.hpp"
#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/zip.hpp"
#include "mapbarber/maps/grid_map.hpp"
#include "mapbarber/maps/key_set.hpp"
#include "mapbarber/maps/octree_io.hpp"

namespace mapbarber::cli {

namespace fs = std::filesystem;

namespace {

// ---- arguments (argparse of __main__.build_parser)

struct Wrong : std::runtime_error {  // wrong arguments: exit code 2
    using std::runtime_error::runtime_error;
};

struct Arguments {
    std::vector<std::string> maps;
    bool info = false, empty_free = false, version = false;
    std::optional<std::string> output;
    std::optional<long> remove_islands, clear_speckles;
    std::optional<std::pair<double, double>> remove_outliers, z_band;
    std::optional<double> resolution;
    double wall_height = 1.0;
};

double number(const std::string& text, const std::string& option) {
    std::size_t used = 0;
    double value = 0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used != text.size() || text.empty()) throw Wrong("argument " + option + ": invalid number: '" + text + "'");
    return value;
}

long whole(const std::string& text, const std::string& option) {
    std::size_t used = 0;
    long value = 0;
    try {
        value = std::stol(text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used != text.size() || text.empty()) throw Wrong("argument " + option + ": invalid int value: '" + text + "'");
    return value;
}

const std::set<std::string> kValued = {"-o", "--output", "--remove-islands", "--clear-speckles", "-r", "--resolution", "--wall-height", "-l", "--language"};
const std::set<std::string> kTwo = {"--remove-outliers", "--z-band"};

Arguments parse(const std::vector<std::string>& given) {
    Arguments a;
    for (std::size_t i = 0; i < given.size(); ++i) {
        std::string option = given[i];
        std::optional<std::string> attached;  // --option=value
        if (option.rfind("--", 0) == 0 && option.find('=') != std::string::npos) attached = option.substr(option.find('=') + 1), option = option.substr(0, option.find('='));
        const auto next = [&]() -> std::string {
            if (attached) return *std::exchange(attached, std::nullopt);
            if (i + 1 >= given.size()) throw Wrong("argument " + option + ": expected one argument");
            return given[++i];
        };
        if (option == "--info") a.info = true;
        else if (option == "--empty-free") a.empty_free = true;
        else if (option == "--version") a.version = true;
        else if (option == "-o" || option == "--output") a.output = next();
        else if (option == "--remove-islands") a.remove_islands = whole(next(), option);
        else if (option == "--clear-speckles") a.clear_speckles = whole(next(), option);
        else if (option == "-r" || option == "--resolution") a.resolution = number(next(), option);
        else if (option == "--wall-height") a.wall_height = number(next(), option);
        else if (option == "-l" || option == "--language") next();  // of the window
        else if (kTwo.count(option)) {
            if (i + 2 >= given.size()) throw Wrong("argument " + option + ": expected 2 arguments");
            const double first = number(given[i + 1], option), second = number(given[i + 2], option);
            i += 2;
            (option == "--z-band" ? a.z_band : a.remove_outliers) = std::pair(first, second);
        } else if (option.size() > 1 && option[0] == '-' && !(std::isdigit(static_cast<unsigned char>(option[1])) || option[1] == '.')) {
            throw Wrong("unrecognized arguments: " + given[i]);
        } else {
            a.maps.push_back(given[i]);
        }
    }
    return a;
}

// ---- what a file holds

enum class Kind { Frames, Voxels, Cloud, Grid };

struct Loaded {
    Kind kind = Kind::Cloud;
    std::unique_ptr<frames::Sequence> sequence;
    // voxels
    std::vector<std::int64_t> keys;
    double resolution = 0.05;
    std::optional<maps::OctreeFile> tree;  // of an octree file with leaves to keep: what the cells do not show
    // points
    io::RecordTable table;
    // grid
    std::unique_ptr<maps::GridMap> grid;
};

Loaded load(const std::string& path) {  // __main__.load
    Loaded out;
    const auto format = io::detect(path);
    if (format == io::Format::Frames) {
        out.kind = Kind::Frames, out.sequence = datasets::open_sequence(path);
        return out;
    }
    if (format == io::Format::Bt || format == io::Format::Ot) {
        out.kind = Kind::Voxels;
        out.tree = maps::read_octree(path);
        out.keys.assign(out.tree->occupied.begin(), out.tree->occupied.end()), out.resolution = out.tree->resolution;
        // A binary octree's leaves are its free space: without any, there is nothing beside the cells (octree._read_bt).
        if (format == io::Format::Bt && out.tree->leaves.size() == 0) out.tree.reset();
        return out;
    }
    if (format == io::Format::Yaml || format == io::Format::Pgm || format == io::Format::Png || format == io::Format::Bmp) {
        out.kind = Kind::Grid, out.grid = maps::GridMap::load(path);
        return out;
    }
    if (format == io::Format::Unknown) throw std::runtime_error("unsupported file format: " + path);
    if (format == io::Format::Npz) {
        const auto names = io::zip_names(path);
        if (std::find(names.begin(), names.end(), "resolution.npy") != names.end()) {  // a voxel archive: its centres on its grid
            out.kind = Kind::Voxels;
            out.resolution = io::read_npz(path, "resolution").value(0);
            const auto table = io::read_cloud(path);
            std::vector<double> xyz(3 * table.size());
            for (std::size_t i = 0; i < table.size(); ++i)
                for (int a = 0; a < 3; ++a) xyz[3 * i + static_cast<std::size_t>(a)] = table.coordinate(i, a);
            out.keys = algo::voxelize(xyz, out.resolution);
            return out;
        }
    }
    out.kind = Kind::Cloud, out.table = io::read_cloud(path);
    return out;
}

std::string text(const char* format, double a, double b = 0) {
    char buffer[128];
    std::snprintf(buffer, sizeof buffer, format, a, b);
    return buffer;
}

using Lines = std::vector<std::pair<std::string, std::string>>;

std::string joined(const Lines& lines) {  // f"{name:<12}{value}"
    std::string out;
    for (const auto& [name, value] : lines) {
        if (!out.empty()) out += "\n";
        out += name + std::string(name.size() < 12 ? 12 - name.size() : 0, ' ') + value;
    }
    return out;
}

void ranges(Lines& lines, const std::array<double, 3>& low, const std::array<double, 3>& high) {
    for (std::size_t a = 0; a < 3; ++a) lines.emplace_back(std::string(1, "xyz"[a]) + " range", text("%+.3f .. %+.3f m", low[a], high[a]));
}

std::string describe(const Loaded& loaded) {  // __main__.describe
    Lines lines;
    if (loaded.kind == Kind::Frames) {
        const auto& s = *loaded.sequence;
        std::size_t labeled = 0;
        std::error_code ec;
        for (std::size_t i = 0; i < s.size(); ++i) labeled += fs::is_regular_file(s.label_path(i), ec);
        lines = {{"type", "frame sequence"}};
        if (!s.dataset().empty()) lines.emplace_back("dataset", s.title()), lines.emplace_back("work folder", s.work_folder().string());
        lines.emplace_back("frames", std::to_string(s.size()));
        lines.emplace_back("scans", s.scan_folder().string());
        lines.emplace_back("poses", s.pose_source().empty() ? "none" : s.pose_source());
        lines.emplace_back("labeled", std::to_string(labeled) + " frames");
        if (s.poses()) {
            double travel = 0;
            for (std::size_t i = 1; i < s.poses()->size(); ++i) travel += ((*s.poses())[i].block<3, 1>(0, 3) - (*s.poses())[i - 1].block<3, 1>(0, 3)).norm();
            lines.emplace_back("path length", text("%.1f m", travel));
        }
        return joined(lines);
    }
    if (loaded.kind == Kind::Voxels) {
        lines = {{"type", "voxel map"}, {"voxel size", text("%g m", loaded.resolution)}, {"voxels", std::to_string(loaded.keys.size())}};
        if (loaded.tree) {
            lines.emplace_back("free cells", std::to_string(loaded.tree->free_cells));
            lines.emplace_back("values", loaded.tree->leaves.graded() ? "graded" : "occupied / free");
            lines.emplace_back("colours", loaded.tree->leaves.colours.empty() ? "no" : "yes");
        }
        if (!loaded.keys.empty()) {
            std::array<std::int64_t, 3> low{}, high{};
            for (std::size_t n = 0; n < loaded.keys.size(); ++n) {
                const auto cell = algo::unpack(loaded.keys[n]);
                for (std::size_t a = 0; a < 3; ++a) low[a] = n ? std::min(low[a], cell[a]) : cell[a], high[a] = n ? std::max(high[a], cell[a]) : cell[a];
            }
            std::array<double, 3> from{}, to{};
            for (std::size_t a = 0; a < 3; ++a) from[a] = static_cast<double>(low[a]) * loaded.resolution, to[a] = static_cast<double>(high[a] + 1) * loaded.resolution;
            ranges(lines, from, to);
        }
        return joined(lines);
    }
    if (loaded.kind == Kind::Cloud) {
        const auto& table = loaded.table;
        std::size_t finite = 0;
        std::array<double, 3> low{}, high{};
        for (std::size_t i = 0; i < table.size(); ++i) {
            const std::array<double, 3> p = {table.coordinate(i, 0), table.coordinate(i, 1), table.coordinate(i, 2)};
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            for (std::size_t a = 0; a < 3; ++a) low[a] = finite ? std::min(low[a], p[a]) : p[a], high[a] = finite ? std::max(high[a], p[a]) : p[a];
            ++finite;
        }
        lines = {{"type", "point cloud"}, {"points", std::to_string(finite)}};
        if (!table.synthetic) {
            std::string names;
            for (const auto& field : table.fields()) names += (names.empty() ? "" : " ") + field.name;
            lines.emplace_back("fields", names);
            const auto labels = io::table_labels(table);
            if (!labels.cls.empty()) {
                std::vector<std::size_t> counts;
                std::size_t labeled = 0;
                for (const auto c : labels.cls) {
                    if (c >= counts.size()) counts.resize(static_cast<std::size_t>(c) + 1);
                    ++counts[c], labeled += c != 0;
                }
                std::string per_class;
                std::size_t seen = 0;
                for (std::size_t n = 0; n < counts.size() && seen < 12; ++n) {  // the first twelve numbers in use, 0 among them
                    if (!counts[n]) continue;
                    ++seen;
                    if (n) per_class += (per_class.empty() ? "" : ", ") + std::to_string(n) + ": " + std::to_string(counts[n]);
                }
                lines.emplace_back("labels", text("%.1f%% labeled, ", 100.0 * static_cast<double>(labeled) / static_cast<double>(labels.cls.size())) + per_class);
            }
        }
        if (finite) ranges(lines, low, high);
        return joined(lines);
    }
    const auto& grid = *loaded.grid;
    const auto& counts = grid.counts();
    return joined({{"type", "2D occupancy grid"},
                   {"size", std::to_string(grid.columns()) + " x " + std::to_string(grid.rows()) + " cells"},
                   {"resolution", text("%g m/cell", grid.resolution())},
                   {"origin", text("%g", grid.origin()[0]) + ", " + text("%g", grid.origin()[1]) + ", " + text("%g", grid.origin()[2])},
                   {"occupied", std::to_string(counts[algo::kOccupied])},
                   {"free", std::to_string(counts[algo::kFree])},
                   {"unknown", std::to_string(counts[algo::kUnknown])}});
}

std::vector<double> coordinates(const io::RecordTable& table) {
    std::vector<double> xyz(3 * table.size());
    for (std::size_t i = 0; i < table.size(); ++i)
        for (int a = 0; a < 3; ++a) xyz[3 * i + static_cast<std::size_t>(a)] = table.coordinate(i, a);
    return xyz;
}

void clean(Loaded& loaded, const Arguments& a, std::ostream& out) {  // __main__.clean
    if (loaded.kind == Kind::Voxels && a.remove_islands.value_or(0)) {
        maps::KeySet set{std::span<const std::int64_t>(loaded.keys)};
        const auto [islands, count] = maps::islands(set, static_cast<std::size_t>(std::max(*a.remove_islands, 0L)));
        set.remove(islands);
        loaded.keys = set.keys();
        out << "removed " << islands.size() << " voxels in " << count << " islands\n";
    }
    if (loaded.kind == Kind::Grid && a.clear_speckles.value_or(0)) {
        const auto [cells, groups] = loaded.grid->clear_speckles(static_cast<std::size_t>(std::max(*a.clear_speckles, 0L)));
        out << "cleared " << cells << " cells in " << groups << " speckles\n";
    }
    if (loaded.kind == Kind::Cloud && a.remove_outliers) {
        std::vector<std::uint32_t> finite;  // points that are no numbers go as well
        for (std::size_t i = 0; i < loaded.table.size(); ++i)
            if (std::isfinite(loaded.table.coordinate(i, 0)) && std::isfinite(loaded.table.coordinate(i, 1)) && std::isfinite(loaded.table.coordinate(i, 2)))
                finite.push_back(static_cast<std::uint32_t>(i));
        io::RecordTable kept = loaded.table.take(finite);
        const auto xyz = coordinates(kept);
        const auto drop = algo::statistical_outliers(xyz, static_cast<std::size_t>(a.remove_outliers->first), a.remove_outliers->second);
        std::vector<bool> gone(kept.size(), false);
        for (const auto i : drop) gone[static_cast<std::size_t>(i)] = true;
        std::vector<std::uint32_t> rows;
        for (std::size_t i = 0; i < kept.size(); ++i)
            if (!gone[i]) rows.push_back(static_cast<std::uint32_t>(i));
        out << "removed " << drop.size() << " outlier points\n";
        loaded.table = kept.take(rows);
    }
}

// (keys, voxel size) of anything (__main__.to_voxels)
std::pair<std::vector<std::int64_t>, double> to_voxels(const Loaded& loaded, const Arguments& a) {
    if (loaded.kind == Kind::Voxels) return {loaded.keys, loaded.resolution};
    if (loaded.kind == Kind::Grid) {
        const auto cells = loaded.grid->copy();
        return {algo::grid_to_voxels(cells, a.wall_height), cells.resolution};
    }
    const auto xyz = coordinates(loaded.table);
    const double resolution = a.resolution ? *a.resolution : estimate_resolution(xyz);
    return {algo::voxelize(xyz, resolution), resolution};
}

// Occupied cells as an octree, a voxel archive, or their centres as points (formats.save_voxels).
void save_voxels(const fs::path& path, const std::vector<std::int64_t>& keys, double resolution, const maps::Leaves* leaves) {
    const auto format = io::format_of_extension(path);
    if (format == io::Format::Bt) return maps::write_bt(path, keys, resolution, leaves);
    if (format == io::Format::Ot) return maps::write_ot(path, keys, resolution, leaves);
    std::vector<double> centres;
    centres.reserve(3 * keys.size());
    for (const auto key : keys)
        for (const double v : algo::center(key, resolution)) centres.push_back(v);
    if (format == io::Format::Npz) return io::write_npz_compressed(path, {{"centers", {keys.size(), 3}, io::Scalar::F8, centres.data()}, {"resolution", {}, io::Scalar::F8, &resolution}});
    auto table = io::coordinates_only(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        for (std::size_t c = 0; c < 3; ++c) table.set(i, table.fields()[c], centres[3 * i + c]);
    io::save_cloud(path, table, format);
}

std::string lower_extension(const fs::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext.empty() ? ext : ext.substr(1);
}

// What the file would lack, in the words of the window (loss.of and loss.describe with the English texts).
std::vector<std::string> losses(const Loaded& loaded, const fs::path& path) {
    std::vector<std::string> out;
    const auto format = io::format_of_extension(path);
    if (loaded.kind == Kind::Voxels) {
        if (!loaded.tree || format == io::Format::Ot) return out;
        if (format != io::Format::Bt && loaded.tree->leaves.has_free()) out.emplace_back("Free space: only occupied cells are written, the rest becomes unknown");
        if (loaded.tree->leaves.graded()) out.emplace_back("Occupancy values: every cell is written as simply occupied or free");
        if (!loaded.tree->leaves.colours.empty()) out.emplace_back("Voxel colours");
    } else if (loaded.kind == Kind::Cloud && !loaded.table.synthetic) {
        const auto join = [](const std::vector<std::string>& names) {
            std::string all;
            for (const auto& name : names) all += (all.empty() ? "" : ", ") + name;
            return all;
        };
        if (const auto dropped = io::cloud_fields(loaded.table, format).second; !dropped.empty()) out.push_back("Point fields: " + join(dropped));
        if (loaded.table.ply_elements && !loaded.table.ply_elements->empty()) out.push_back("Other parts of the PLY file: " + join(*loaded.table.ply_elements));
    }
    return out;
}

void write(const std::string& path, const Loaded& loaded, const Arguments& a, std::ostream& out, std::ostream& err) {  // __main__.write
    const std::string ext = lower_extension(path);
    std::optional<Kind> target;
    if (ext == "bt" || ext == "ot") target = Kind::Voxels;
    else if (ext == "yaml" || ext == "pgm" || ext == "png" || ext == "bmp") target = Kind::Grid;
    else if (ext == "pcd" || ext == "ply" || ext == "xyz" || ext == "npy") target = Kind::Cloud;
    else if (ext == "npz") target = loaded.kind;
    if (!target) throw std::runtime_error("unsupported output type: " + path);
    if (*target != Kind::Grid)
        for (const auto& line : losses(loaded, path)) err << "mapbarber: not stored in " << fs::path(path).filename().string() << ": " << line << "\n";
    if (*target == Kind::Cloud && loaded.kind == Kind::Cloud) {
        io::save_cloud(path, loaded.table);
    } else if (*target == Kind::Grid && loaded.kind == Kind::Grid) {
        loaded.grid->save(path);
    } else if (*target == Kind::Grid) {
        const auto [keys, resolution] = to_voxels(loaded, a);
        const double low = a.z_band ? std::min(a.z_band->first, a.z_band->second) : -std::numeric_limits<double>::infinity();
        const double high = a.z_band ? std::max(a.z_band->first, a.z_band->second) : std::numeric_limits<double>::infinity();
        maps::GridMap(algo::voxels_to_grid(keys, resolution, low, high, a.empty_free ? algo::kFree : algo::kUnknown)).save(path);
    } else if (loaded.kind == Kind::Voxels) {
        save_voxels(path, loaded.keys, loaded.resolution, loaded.tree ? &loaded.tree->leaves : nullptr);
    } else {
        const auto [keys, resolution] = to_voxels(loaded, a);
        save_voxels(path, keys, resolution, nullptr);
    }
    out << "wrote " << path << "\n";
}

}  // namespace

double estimate_resolution(const std::vector<double>& xyz, double fallback) {
    const std::size_t n = xyz.size() / 3;
    if (n < 2) return fallback;
    const std::size_t stride = std::max<std::size_t>(1, n / 200'000);
    std::vector<double> steps;
    double extent = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        std::vector<double> values;
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (std::size_t i = 0; i < n; i += stride) {
            const double v = xyz[3 * i + axis];
            // One coordinate that is no number makes numpy's extent no number, and the Python version falls back.
            if (!std::isfinite(v)) return fallback;
            values.push_back(std::nearbyint(v * 1e6) / 1e6);  // numpy.round(v, 6)
            low = std::min(low, v), high = std::max(high, v);
        }
        extent = std::max(extent, high - low);
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        if (values.size() < 2) continue;
        double least = std::numeric_limits<double>::infinity();
        for (std::size_t k = 1; k < values.size(); ++k) least = std::min(least, values[k] - values[k - 1]);
        steps.push_back(least);
    }
    if (steps.empty()) return fallback;
    const double step = std::round(*std::min_element(steps.begin(), steps.end()) * 1e6) / 1e6;
    return step >= 1e-3 && extent / step <= 4096 ? step : fallback;
}

bool headless(const std::vector<std::string>& arguments) {
    for (const auto& one : arguments) {
        const std::string option = one.substr(0, one.find('='));
        if (option == "--info" || option == "-o" || option == "--output" || option == "--version" || option == "--remove-islands" || option == "--clear-speckles" ||
            option == "--remove-outliers")
            return true;
    }
    return false;
}

int run(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& err, const std::string& version) {
    Arguments a;
    try {
        a = parse(arguments);
        if (a.version) return out << "mapbarber " << version << "\n", 0;
        if (!a.output && !a.info) throw Wrong("cleaning options need --output");
        if (a.maps.size() != 1) throw Wrong("--output and --info need exactly one input file");
    } catch (const Wrong& wrong) {
        err << "mapbarber: error: " << wrong.what() << "\n";
        return 2;
    }
    Loaded loaded;
    try {
        loaded = load(a.maps[0]);
    } catch (const std::exception& error) {
        err << "mapbarber: cannot open " << a.maps[0] << ": " << error.what() << "\n";
        return 1;
    }
    if (a.info) out << describe(loaded) << "\n";
    if (loaded.kind == Kind::Frames) {
        if (a.output) err << "mapbarber: a folder of frames can only be inspected with --info; open it to label it\n";
        return a.output ? 1 : 0;
    }
    try {
        clean(loaded, a, out);
        if (a.output) write(*a.output, loaded, a, out, err);
    } catch (const std::exception& error) {
        err << "mapbarber: " << error.what() << "\n";
        return 1;
    }
    return 0;
}

}  // namespace mapbarber::cli
