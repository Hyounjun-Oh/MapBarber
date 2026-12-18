// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/labels/box_io.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

#include "mapbarber/io/safe_write.hpp"

namespace mapbarber::labels {

using json = nlohmann::ordered_json;

namespace {
constexpr const char* kOptional[] = {"points", "score", "left", "key", "accepted", "source"};

// float.__repr__: the shortest decimal that reads back the same, in Python's spelling (1e-05, 1e+16, 2.0).
std::string python_float(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Infinity" : "-Infinity";
    char digits[64];
    const auto scientific = std::to_chars(digits, digits + sizeof digits, value, std::chars_format::scientific);
    const std::string sci(digits, scientific.ptr);  // d.ddde±XX
    const auto e = sci.find('e');
    const int exponent = std::stoi(sci.substr(e + 1));
    std::string mantissa = sci.substr(0, e);
    const bool negative = mantissa.front() == '-';
    if (negative) mantissa.erase(0, 1);
    std::string bare;
    for (const char c : mantissa)
        if (c != '.') bare += c;
    if (exponent < -4 || exponent >= 16) {
        std::string out = (negative ? "-" : "") + bare.substr(0, 1) + (bare.size() > 1 ? "." + bare.substr(1) : "");
        char tail[16];
        std::snprintf(tail, sizeof tail, "e%c%02d", exponent < 0 ? '-' : '+', std::abs(exponent));
        return out + tail;
    }
    std::string out;
    if (exponent < 0) {
        out = "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + bare;
    } else if (static_cast<std::size_t>(exponent) + 1 >= bare.size()) {
        out = bare + std::string(static_cast<std::size_t>(exponent) + 1 - bare.size(), '0') + ".0";
    } else {
        out = bare.substr(0, static_cast<std::size_t>(exponent) + 1) + "." + bare.substr(static_cast<std::size_t>(exponent) + 1);
    }
    return (negative ? "-" : "") + out;
}

// json.encoder's string escaping: \" \\ \n \r \t \b \f, other control characters as \u00XX, and with ensure_ascii
// everything past ASCII as \uXXXX (surrogate pairs past the BMP). Without it, UTF-8 is kept as it is.
void quote(std::string& out, const std::string& text, bool ensure_ascii) {
    static constexpr char hex[] = "0123456789abcdef";
    auto unit = [&](unsigned value) {
        out += "\\u";
        for (int shift = 12; shift >= 0; shift -= 4) out += hex[(value >> shift) & 15];
    };
    out += '"';
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        switch (c) {
            case '"': out += "\\\""; ++i; continue;
            case '\\': out += "\\\\"; ++i; continue;
            case '\n': out += "\\n"; ++i; continue;
            case '\r': out += "\\r"; ++i; continue;
            case '\t': out += "\\t"; ++i; continue;
            case '\b': out += "\\b"; ++i; continue;
            case '\f': out += "\\f"; ++i; continue;
            default: break;
        }
        if (c < 0x20) { unit(c), ++i; continue; }
        if (c < 0x80 || !ensure_ascii) { out += static_cast<char>(c), ++i; continue; }
        const int length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        unsigned code = c & (length == 4 ? 0x07 : length == 3 ? 0x0F : 0x1F);
        for (int k = 1; k < length && i + static_cast<std::size_t>(k) < text.size(); ++k) code = (code << 6) | (static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]) & 0x3F);
        i += static_cast<std::size_t>(length);
        if (code >= 0x10000) {
            code -= 0x10000;
            unit(0xD800 | (code >> 10)), unit(0xDC00 | (code & 0x3FF));
        } else {
            unit(code);
        }
    }
    out += '"';
}

void write(std::string& out, const json& value, int indent, int depth, bool ascii) {
    const bool lines = indent >= 0;
    const std::string pad(lines ? static_cast<std::size_t>(indent * (depth + 1)) : 0, ' ');
    const std::string close(lines ? static_cast<std::size_t>(indent * depth) : 0, ' ');
    const char* open_gap = lines ? "\n" : "";
    const char* gap = lines ? ",\n" : ", ";
    switch (value.type()) {
        case json::value_t::object: {
            if (value.empty()) { out += "{}"; return; }
            out += std::string("{") + open_gap;
            bool first = true;
            for (const auto& [key, item] : value.items()) {
                if (!first) out += gap;
                first = false;
                out += pad;
                quote(out, key, ascii);
                out += ": ";
                write(out, item, indent, depth + 1, ascii);
            }
            out += open_gap + close + "}";
            return;
        }
        case json::value_t::array: {
            if (value.empty()) { out += "[]"; return; }
            out += std::string("[") + open_gap;
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (i) out += gap;
                out += pad;
                write(out, value[i], indent, depth + 1, ascii);
            }
            out += open_gap + close + "]";
            return;
        }
        case json::value_t::number_float: out += python_float(value.get<double>()); return;
        case json::value_t::string: quote(out, value.get_ref<const std::string&>(), ascii); return;
        default: out += value.dump(); return;  // ints, bools, null
    }
}
}  // namespace

std::string python_json(const json& value, int indent, bool ensure_ascii) {
    std::string out;
    write(out, value, indent, 0, ensure_ascii);
    return out;
}

std::vector<Box> load_boxes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    const json document = json::parse(in);
    std::vector<Box> out;
    for (const auto& row : document.value("boxes", json::array())) {
        if (!row.contains("center") || !row.contains("size") || !row.contains("yaw")) continue;
        Box box;
        box.cls = row.value("class", json(0)).get<std::uint16_t>();
        box.instance = row.value("instance", json(0)).get<std::uint32_t>();
        for (int i = 0; i < 3; ++i) box.center[i] = row["center"][i].get<double>(), box.size[i] = row["size"][i].get<double>();
        box.yaw = row["yaw"].get<double>();
        for (const char* key : kOptional)
            if (row.contains(key)) box.extra[key] = row[key];
        box.read = {row.contains("instance"), row["center"], row["size"], row["yaw"]};
        out.push_back(std::move(box));
    }
    return out;
}

void save_boxes(const std::filesystem::path& path, const std::vector<Box>& boxes, const ClassList& classes,
                const std::optional<std::string>& frame) {
    json rows = json::array();
    for (const auto& box : boxes) {
        json row = json::object();
        // Values as read while they are unchanged (Python keeps the JSON value); changed ones as floats.
        const auto same = [](const json& read, const double* values, std::size_t count) {
            if (count == 1) return read.is_number() && read.get<double>() == values[0];
            if (!read.is_array() || read.size() != count) return false;
            for (std::size_t i = 0; i < count; ++i)
                if (!read[i].is_number() || read[i].get<double>() != values[i]) return false;
            return true;
        };
        row["class"] = box.cls;
        if (box.read.has_instance) row["instance"] = box.instance;
        row["center"] = same(box.read.center, box.center.data(), 3) ? box.read.center : json(box.center);
        row["size"] = same(box.read.size, box.size.data(), 3) ? box.read.size : json(box.size);
        row["yaw"] = same(box.read.yaw, &box.yaw, 1) ? box.read.yaw : json(box.yaw);
        for (const char* key : kOptional)
            if (box.extra.contains(key)) row[key] = box.extra[key];
        row["name"] = classes.name(box.cls);
        rows.push_back(std::move(row));
    }
    json document = json::object();
    if (frame) document["frame"] = *frame;
    document["boxes"] = std::move(rows);
    io::write_replacing(path, [&](std::ostream& out) { out << python_json(document); });
}

}  // namespace mapbarber::labels
