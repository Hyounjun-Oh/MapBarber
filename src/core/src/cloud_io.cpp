// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/cloud_io.hpp"
#include "mapbarber/io/las.hpp"
#include "mapbarber/io/zip.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <system_error>

#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"

namespace mapbarber::io {

namespace fs = std::filesystem;

namespace {

[[noreturn]] void fail(const std::string& why) { throw std::runtime_error(why); }

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string upper(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

std::string read_all(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::system_error(errno, std::generic_category(), "cannot open " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string join(const std::vector<std::string>& words, std::string_view between = " ") {
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (i) out += between;
        out += words[i];
    }
    return out;
}

// ---- PCD

RecordTable read_pcd(const fs::path& path) {
    const std::string data = read_all(path);
    std::map<std::string, std::vector<std::string>> header;
    std::size_t pos = 0;
    for (;;) {
        const auto end = data.find('\n', pos);
        if (end == std::string::npos) fail("PCD header has no DATA line");
        std::string_view line(data.data() + pos, end - pos);
        pos = end + 1;
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        const auto space = line.find(' ');
        const std::string key = upper(line.substr(0, space));
        std::vector<std::string> values;
        if (space != std::string_view::npos)
            for (const auto word : text::split(line.substr(space + 1))) values.emplace_back(word);
        header[key] = values;
        if (key == "DATA") break;
    }
    auto need = [&](const char* key) -> const std::vector<std::string>& {
        const auto it = header.find(key);
        if (it == header.end()) fail(std::string("PCD header has no ") + key + " line");
        return it->second;
    };
    std::vector<std::string> names;
    for (const auto& name : need("FIELDS")) names.push_back(lower(name));
    const auto& sizes = need("SIZE");
    const auto& kinds = need("TYPE");
    std::vector<std::uint32_t> counts(names.size(), 1);
    if (header.count("COUNT"))
        for (std::size_t i = 0; i < names.size() && i < header["COUNT"].size(); ++i)
            counts[i] = static_cast<std::uint32_t>(std::stoul(header["COUNT"][i]));
    const std::size_t total = header.count("POINTS") ? std::stoull(header["POINTS"].at(0))
                                                     : std::stoull(need("WIDTH").at(0)) * std::stoull(need("HEIGHT").at(0));
    const std::string mode = lower(need("DATA").at(0));
    for (const char* axis : {"x", "y", "z"})
        if (std::find(names.begin(), names.end(), axis) == names.end()) fail("PCD file has no x, y, z fields");
    PcdLayout layout;
    if (header.count("VIEWPOINT")) layout.viewpoint = join(header["VIEWPOINT"]);
    layout.width = header.count("WIDTH") ? std::stoull(header["WIDTH"].at(0)) : total;
    layout.height = header.count("HEIGHT") ? std::stoull(header["HEIGHT"].at(0)) : 1;
    std::vector<Field> fields;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto type = from_pcd(kinds.at(i).empty() ? '?' : kinds.at(i)[0], std::stoi(sizes.at(i)));
        if (!type) fail("PCD field '" + names[i] + "' has an unsupported type " + kinds.at(i) + sizes.at(i));
        fields.push_back({names[i], *type, counts[i]});
    }
    if (mode == "binary") {
        RecordTable table(fields, total);
        if (data.size() < pos + table.bytes().size()) fail("PCD file is shorter than its header says");
        std::memcpy(table.bytes().data(), data.data() + pos, table.bytes().size());
        table.pcd = layout;
        return table;
    }
    if (mode == "ascii") {
        const auto rows = text::loadtxt(text::lines(std::string_view(data).substr(pos)));
        RecordTable table(fields, rows.size());
        for (std::size_t r = 0; r < rows.size(); ++r) {
            std::size_t column = 0;
            for (const auto& field : table.fields())
                for (std::uint32_t k = 0; k < field.count; ++k) {
                    if (column >= rows[r].size()) fail("PCD ascii row " + std::to_string(r + 1) + " has too few values");
                    table.set(r, field, rows[r][column++], k);
                }
        }
        table.pcd = layout;
        return table;
    }
    fail("PCD DATA mode '" + mode + "' is not supported; convert the file to ascii or binary");
}

void write_pcd(std::ostream& out, const RecordTable& table) {
    std::vector<std::string> names, sizes, kinds, counts;
    for (const auto& field : table.fields()) {
        names.push_back(field.name);
        sizes.push_back(std::to_string(size_of(field.type)));
        kinds.emplace_back(1, pcd_kind(field.type));
        counts.push_back(std::to_string(field.count));
    }
    std::size_t width = table.size(), height = 1;
    if (table.pcd && table.pcd->height > 1 && table.pcd->width * table.pcd->height == table.size()) {
        width = table.pcd->width;
        height = table.pcd->height;
    }
    out << "# .PCD v0.7 - Point Cloud Data file format\nVERSION 0.7\nFIELDS " << join(names) << "\nSIZE " << join(sizes)
        << "\nTYPE " << join(kinds) << "\nCOUNT " << join(counts) << "\nWIDTH " << width << "\nHEIGHT " << height
        << "\nVIEWPOINT " << (table.pcd ? table.pcd->viewpoint : PcdLayout{}.viewpoint) << "\nPOINTS " << table.size()
        << "\nDATA binary\n";
    out.write(reinterpret_cast<const char*>(table.bytes().data()), static_cast<std::streamsize>(table.bytes().size()));
}

// ---- PLY

const std::map<std::string, Scalar, std::less<>> kPlyTypes = {
    {"char", Scalar::I1}, {"int8", Scalar::I1}, {"uchar", Scalar::U1}, {"uint8", Scalar::U1}, {"short", Scalar::I2},
    {"int16", Scalar::I2}, {"ushort", Scalar::U2}, {"uint16", Scalar::U2}, {"int", Scalar::I4}, {"int32", Scalar::I4},
    {"uint", Scalar::U4}, {"uint32", Scalar::U4}, {"float", Scalar::F4}, {"float32", Scalar::F4}, {"double", Scalar::F8},
    {"float64", Scalar::F8}};

std::string_view ply_name(Scalar type) {
    switch (type) {
        case Scalar::I1: return "char";
        case Scalar::U1: return "uchar";
        case Scalar::I2: return "short";
        case Scalar::U2: return "ushort";
        case Scalar::I4: return "int";
        case Scalar::U4: return "uint";
        case Scalar::F4: return "float";
        case Scalar::F8: return "double";
        default: return {};
    }
}

RecordTable read_ply(const fs::path& path) {
    const std::string data = read_all(path);
    const auto end = data.find("end_header");
    if (data.rfind("ply", 0) != 0 || end == std::string::npos) fail("not a PLY file");
    const std::size_t body = data.find('\n', end) + 1;
    std::string format, element;
    std::size_t count = 0;
    bool first = true;
    std::vector<Field> fields;
    std::vector<std::string> others;
    for (const auto line : text::lines(std::string_view(data).substr(0, end))) {
        const auto words = text::split(line);
        if (words.empty()) continue;
        if (words[0] == "format") {
            format = std::string(words.at(1));
        } else if (words[0] == "element") {
            element = std::string(words.at(1));
            if (element == "vertex") {
                count = std::stoull(std::string(words.at(2)));
            } else if (first) {
                fail("PLY files must list the vertex element first");
            } else if (std::stoull(std::string(words.at(2))) != 0) {
                others.push_back(element);
            }
            first = false;
        } else if (words[0] == "property" && element == "vertex") {
            if (words.at(1) == "list") fail("PLY list properties on vertices are not supported");
            const auto type = kPlyTypes.find(words.at(1));
            if (type == kPlyTypes.end()) fail("PLY property type '" + std::string(words.at(1)) + "' is not known");
            fields.push_back({std::string(words.at(2)), type->second});
        }
    }
    for (const char* axis : {"x", "y", "z"})
        if (std::none_of(fields.begin(), fields.end(), [&](const Field& f) { return f.name == axis; }))
            fail("PLY file has no x, y, z vertex properties");
    if (format == "ascii") {
        auto all = text::lines(std::string_view(data).substr(body));
        if (all.size() > count) all.resize(count);
        const auto rows = text::loadtxt(all);
        RecordTable table(fields, rows.size());
        for (std::size_t r = 0; r < rows.size(); ++r)
            for (std::size_t c = 0; c < table.fields().size(); ++c) {
                if (c >= rows[r].size()) fail("PLY ascii vertex " + std::to_string(r + 1) + " has too few values");
                table.set(r, table.fields()[c], rows[r][c]);
            }
        table.ply_elements = others;
        return table;
    }
    RecordTable table(fields, count);
    if (data.size() < body + table.bytes().size()) fail("PLY file is shorter than its header says");
    std::memcpy(table.bytes().data(), data.data() + body, table.bytes().size());
    if (format != "binary_little_endian") {  // big endian: turn every value around
        for (std::size_t r = 0; r < table.size(); ++r)
            for (const auto& field : table.fields())
                std::reverse(table.record(r) + field.offset, table.record(r) + field.offset + size_of(field.type));
    }
    table.ply_elements = others;
    return table;
}

// ---- text

RecordTable read_named_text(const std::string& data, const std::vector<std::string>& names) {
    std::string commas = data;
    std::replace(commas.begin(), commas.end(), ',', ' ');
    std::vector<std::string_view> kept;
    for (const auto line : text::lines(commas))
        if (line.empty() || line.front() != '#') kept.push_back(line);
    const auto rows = text::loadtxt(kept);
    if (!rows.empty() && rows.front().size() < names.size()) fail("the text file has fewer columns than its header names");
    std::vector<Field> fields;
    for (const auto& name : names) {
        Scalar type = Scalar::F8;
        if (name == "red" || name == "green" || name == "blue") type = Scalar::U1;
        else if (name == "label") type = Scalar::U2;
        else if (name == "instance") type = Scalar::U4;
        fields.push_back({name, type});
    }
    RecordTable table(fields, rows.size());
    for (std::size_t r = 0; r < rows.size(); ++r)
        for (std::size_t c = 0; c < names.size(); ++c) table.set(r, table.fields()[c], rows[r][c]);
    return table;
}

RecordTable read_xyz(const fs::path& path) {
    const std::string data = read_all(path);
    std::vector<std::string> names;
    if (!data.empty() && data.front() == '#') {
        std::string head(data.substr(1, data.find('\n') == std::string::npos ? std::string::npos : data.find('\n') - 1));
        head.erase(0, head.find_first_not_of('#'));
        std::replace(head.begin(), head.end(), ',', ' ');
        for (const auto word : text::split(head)) names.emplace_back(word);
    }
    if (names.size() >= 3 && names[0] == "x" && names[1] == "y" && names[2] == "z" &&
        std::find(names.begin(), names.end(), "label") != names.end())
        return read_named_text(data, names);
    std::vector<std::array<double, 3>> rows;
    std::vector<std::array<double, 3>> colours;
    bool every_colour = true;
    for (const auto raw : text::lines(data)) {
        std::string line(raw);
        std::replace(line.begin(), line.end(), ',', ' ');
        std::replace(line.begin(), line.end(), ';', ' ');
        const auto words = text::split(line);
        if (words.size() < 3) continue;
        const auto x = text::to_double(words[0]), y = text::to_double(words[1]), z = text::to_double(words[2]);
        if (!x || !y || !z) continue;
        rows.push_back({*x, *y, *z});
        if (words.size() >= 6) {
            const auto r = text::to_double(words[3]), g = text::to_double(words[4]), b = text::to_double(words[5]);
            if (r && g && b) {
                colours.push_back({*r, *g, *b});
                continue;
            }
        }
        every_colour = false;
    }
    double low = 0, high = 0;
    if (every_colour && !rows.empty()) {
        low = high = colours.front()[0];
        for (const auto& c : colours)
            for (const double v : c) low = std::min(low, v), high = std::max(high, v);
    }
    const bool coloured = every_colour && !rows.empty() && low >= 0 && high <= 255;
    if (!coloured) {
        RecordTable table = coordinates_only(rows.size());
        for (std::size_t r = 0; r < rows.size(); ++r)
            for (int axis = 0; axis < 3; ++axis) table.set(r, table.fields()[axis], rows[r][axis]);
        return table;
    }
    RecordTable table({{"x", Scalar::F4}, {"y", Scalar::F4}, {"z", Scalar::F4}, {"red", Scalar::U1}, {"green", Scalar::U1},
                       {"blue", Scalar::U1}},
                      rows.size());
    const double scale = high <= 1.0 ? 255.0 : 1.0;
    auto precise = memory::Buffer<double>::uninitialized(3 * rows.size(), memory::Category::Points);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        for (int axis = 0; axis < 3; ++axis) {
            table.set(r, table.fields()[axis], rows[r][axis]);
            precise[3 * r + axis] = rows[r][axis];
        }
        for (int c = 0; c < 3; ++c) table.set(r, table.fields()[3 + c], std::nearbyint(colours[r][c] * scale));
    }
    // Python keeps the text's float64 coordinates (for drawing and for saving as text, .bin or .npy) apart from
    // the table, whose x y z are float32 like formats._xyz_table; PCD and PLY get the table.
    table.keep_precise_coordinates(std::move(precise));
    return table;
}

// ---- raw scans and arrays

RecordTable read_bin(const fs::path& path) {
    const std::string data = read_all(path);
    if (data.size() % 4) fail("the .bin file does not hold whole x y z (intensity) records");
    const std::size_t values = data.size() / 4;
    const bool nuscenes = lower(path.filename().string()).ends_with(".pcd.bin");
    const std::array<std::size_t, 3> widths = nuscenes ? std::array<std::size_t, 3>{5, 4, 3} : std::array<std::size_t, 3>{4, 5, 3};
    std::size_t width = 0;
    for (const auto w : widths)
        if (values && values % w == 0) {
            width = w;
            break;
        }
    if (!width) fail("the .bin file does not hold whole x y z (intensity) records");
    static const char* kNames[] = {"x", "y", "z", "intensity", "ring"};
    std::vector<Field> fields;
    for (std::size_t i = 0; i < width; ++i) fields.push_back({kNames[i], Scalar::F4});
    RecordTable table(fields, values / width);
    std::memcpy(table.bytes().data(), data.data(), data.size());  // float32 records, already packed
    return table;
}

// formats._array_points: the last axis is what each point has, x y z and perhaps more.
RecordTable array_points(NpyArray array) {
    const std::size_t columns = array.shape.size() > 1 ? array.shape.back() : 3;
    if (columns < 3 || columns > 64) fail("the .npy array does not hold rows of x y z");
    if (columns > 3) {  // x y z and more, such as N x 4 with an intensity: taking it for rows of three would mix them up
        std::vector<Field> fields;
        for (std::size_t c = 0; c < columns; ++c) fields.push_back({c < 3 ? std::string(1, "xyz"[c]) : c == 3 ? "intensity" : "column_" + std::to_string(c + 1), array.type});
        return RecordTable(std::move(fields), std::move(array.data));
    }
    if (array.count() % 3) fail("the .npy array does not hold whole x y z rows");
    RecordTable table = coordinates_only(array.count() / 3);
    for (std::size_t i = 0; i < array.count(); ++i) table.set(i / 3, table.fields()[i % 3], array.value(i));
    return table;
}

RecordTable read_npy_points(const fs::path& path) { return array_points(read_npy(path, memory::Category::Points)); }

// The archive's centers, points or xyz array, else its first.
RecordTable read_npz_points(const fs::path& path) {
    const auto names = zip_names(path);
    std::string chosen;
    for (const char* name : {"centers.npy", "points.npy", "xyz.npy"})
        if (chosen.empty() && std::find(names.begin(), names.end(), name) != names.end()) chosen = name;
    if (chosen.empty()) {
        if (names.empty()) fail("the .npz archive holds no arrays: " + path.string());
        chosen = names.front();
    }
    if (!chosen.ends_with(".npy")) fail("the .npz archive holds something other than arrays: " + path.string());
    return array_points(read_npz(path, chosen.substr(0, chosen.size() - 4), memory::Category::Points));
}

// ---- writing

RecordTable xyz_table(const RecordTable& source) {  // formats._xyz_table: float32 x y z
    RecordTable table({{"x", Scalar::F4}, {"y", Scalar::F4}, {"z", Scalar::F4}}, source.size(), memory::Category::Scratch);
    for (std::size_t i = 0; i < source.size(); ++i)
        for (int axis = 0; axis < 3; ++axis) table.set(i, table.fields()[axis], source.coordinate(i, axis));
    return table;
}

void write_ply(std::ostream& out, const RecordTable& table) {
    const auto fits = cloud_fields(table, Format::Ply).first;
    std::vector<const Field*> kept;
    std::string props;
    for (const auto& name : fits) {
        kept.push_back(table.find(name));
        props += "property " + std::string(ply_name(kept.back()->type)) + " " + name + "\n";
    }
    out << "ply\nformat binary_little_endian 1.0\nelement vertex " << table.size() << "\n" << props << "end_header\n";
    std::string row;
    for (std::size_t r = 0; r < table.size(); ++r) {
        row.clear();
        for (const Field* field : kept)
            row.append(reinterpret_cast<const char*>(table.record(r) + field->offset), field->bytes());
        out.write(row.data(), static_cast<std::streamsize>(row.size()));
    }
}

void write_text(std::ostream& out, const RecordTable& table, bool csv) {
    const auto fits = cloud_fields(table, Format::Xyz).first;
    std::vector<const Field*> extra;
    for (std::size_t i = 3; i < fits.size(); ++i) extra.push_back(table.find(fits[i]));
    const bool named = std::any_of(extra.begin(), extra.end(), [](const Field* f) { return f->name == "label"; });
    const char between = csv && !named ? ',' : ' ';
    if (named) {
        out << "# x y z";
        for (const Field* field : extra) out << ' ' << field->name;
        out << '\n';
    }
    char number[64];
    for (std::size_t r = 0; r < table.size(); ++r) {
        for (int axis = 0; axis < 3; ++axis) {
            std::snprintf(number, sizeof number, "%.6f", table.coordinate(r, axis));
            if (axis) out << between;
            out << number;
        }
        for (const Field* field : extra) {
            std::snprintf(number, sizeof number, "%lld", static_cast<long long>(table.get(r, *field)));
            out << between << number;
        }
        out << '\n';
    }
}

void write_bin(std::ostream& out, const RecordTable& table) {
    const Field* intensity = table.synthetic ? nullptr : table.find("intensity");
    std::vector<float> row(4);
    for (std::size_t r = 0; r < table.size(); ++r) {
        for (int axis = 0; axis < 3; ++axis) row[axis] = static_cast<float>(table.coordinate(r, axis));
        row[3] = intensity ? static_cast<float>(table.get(r, *intensity)) : 0.0f;
        out.write(reinterpret_cast<const char*>(row.data()), 16);
    }
}

memory::Buffer<double> xyz_values(const RecordTable& table) {
    auto values = memory::Buffer<double>::uninitialized(table.size() * 3, memory::Category::Scratch);
    for (std::size_t r = 0; r < table.size(); ++r)
        for (int axis = 0; axis < 3; ++axis) values[3 * r + axis] = table.coordinate(r, axis);
    return values;
}

void write_npy(std::ostream& out, const RecordTable& table) { write_npy_xyz(out, table.size(), xyz_values(table).data()); }

void write_npz(std::ostream& out, const RecordTable& table) {  // numpy.savez_compressed(f, points=xyz)
    const auto values = xyz_values(table);
    write_npz_compressed(out, {{"points", {table.size(), 3}, Scalar::F8, values.data()}});
}

}  // namespace

std::string_view format_name(Format format) noexcept {
    static constexpr std::string_view names[] = {"", "bt", "ot", "pcd", "ply", "xyz", "npy", "npz", "yaml", "pgm", "png", "bmp", "bin", "las", "frames"};
    return names[static_cast<int>(format)];
}

Format format_of_extension(const fs::path& path) noexcept {
    static const std::map<std::string, Format> kExtensions = {
        {".bt", Format::Bt}, {".ot", Format::Ot}, {".pcd", Format::Pcd}, {".ply", Format::Ply}, {".xyz", Format::Xyz},
        {".txt", Format::Xyz}, {".csv", Format::Xyz}, {".npy", Format::Npy}, {".npz", Format::Npz}, {".yaml", Format::Yaml},
        {".yml", Format::Yaml}, {".pgm", Format::Pgm}, {".png", Format::Png}, {".bmp", Format::Bmp}, {".bin", Format::Bin},
        {".las", Format::Las}, {".laz", Format::Las}};
    const auto found = kExtensions.find(lower(path.extension().string()));
    return found == kExtensions.end() ? Format::Unknown : found->second;
}

Format detect(const fs::path& path) {
    const std::string text = path.string();
    if (std::error_code ec; fs::is_directory(text.substr(0, text.find("::")), ec)) return Format::Frames;
    const Format by_name = format_of_extension(path);
    std::error_code ec;
    if (by_name != Format::Unknown || !fs::is_regular_file(path, ec)) return by_name;
    std::ifstream in(path, std::ios::binary);
    char head[64] = {};
    in.read(head, sizeof head);
    const std::string_view start(head, static_cast<std::size_t>(in.gcount()));
    if (start.starts_with("# Octomap OcTree binary file")) return Format::Bt;
    if (start.starts_with("# Octomap OcTree file")) return Format::Ot;
    if (start.starts_with("ply")) return Format::Ply;
    if (start.starts_with("# .PCD") || start.starts_with("VERSION")) return Format::Pcd;
    if (start.starts_with("\x93NUMPY")) return Format::Npy;
    if (start.starts_with("P5") || start.starts_with("P2")) return Format::Pgm;
    return Format::Unknown;
}

RecordTable read_cloud(const fs::path& path) {
    RecordTable table;
    switch (detect(path)) {
        case Format::Pcd: table = read_pcd(path); break;
        case Format::Ply: table = read_ply(path); break;
        case Format::Xyz: table = read_xyz(path); break;
        case Format::Bin: table = read_bin(path); break;
        case Format::Npy: table = read_npy_points(path); break;
        case Format::Npz: table = read_npz_points(path); break;
        case Format::Las: table = read_las(path); break;
        default: fail("not a point file: " + path.string());
    }
    for (std::size_t r = 0; r < table.size(); ++r)
        if (std::isfinite(table.coordinate(r, 0)) && std::isfinite(table.coordinate(r, 1)) && std::isfinite(table.coordinate(r, 2)))
            return table;
    fail("no x, y, z coordinates were found in the file");
}

std::pair<std::vector<std::string>, std::vector<std::string>> cloud_fields(const RecordTable& table, Format format) {
    if (table.synthetic) return {};
    std::vector<std::string> names, fits;
    for (const auto& field : table.fields()) names.push_back(field.name);
    auto has = [&](std::string_view name) { return table.has(name); };
    switch (format) {
        case Format::Pcd: return {names, {}};
        case Format::Las:
            for (const auto& field : table.fields())
                if (field.count == 1) fits.push_back(field.name);
            break;
        case Format::Bin:
            for (const char* name : {"x", "y", "z", "intensity"})
                if (has(name)) fits.emplace_back(name);
            break;
        case Format::Ply:
            for (const auto& field : table.fields())
                if (field.count == 1 && !ply_name(field.type).empty()) fits.push_back(field.name);
            break;
        case Format::Xyz:
            fits = {"x", "y", "z"};
            if (has("red") && has("green") && has("blue")) fits.insert(fits.end(), {"red", "green", "blue"});
            for (const char* name : {"label", "instance"})
                if (has(name)) fits.emplace_back(name);
            break;
        default: fits = {"x", "y", "z"};
    }
    std::vector<std::string> rest;
    for (const auto& name : names)
        if (std::find(fits.begin(), fits.end(), name) == fits.end()) rest.push_back(name);
    return {fits, rest};
}

void save_cloud(const fs::path& path, const RecordTable& table, Format format) {
    if (format == Format::Unknown) format = format_of_extension(path);
    const bool csv = lower(path.extension().string()) == ".csv";
    write_replacing(path, [&](std::ostream& out) {
        switch (format) {
            case Format::Pcd:
                if (table.synthetic) write_pcd(out, xyz_table(table)); else write_pcd(out, table);
                break;
            case Format::Ply:
                if (table.synthetic) write_ply(out, xyz_table(table)); else write_ply(out, table);
                break;
            case Format::Xyz: write_text(out, table, csv); break;
            case Format::Bin: write_bin(out, table); break;
            case Format::Npy: write_npy(out, table); break;
            case Format::Npz: write_npz(out, table); break;
            case Format::Las: write_las(out, table, lower(path.extension().string()) == ".laz"); break;
            default: fail("saving " + std::string(format_name(format)) + " point files is not supported: " + path.string());
        }
    });
}

}  // namespace mapbarber::io
