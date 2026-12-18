// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/npy.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <ostream>
#include <stdexcept>
#include <string>

namespace mapbarber::io {

std::size_t NpyArray::count() const noexcept {
    std::size_t total = 1;
    for (const auto extent : shape) total *= extent;
    return total;
}

namespace {
[[noreturn]] void broken(const std::string& where, const std::string& why) { throw std::runtime_error(where + ": " + why); }
[[noreturn]] void broken(const std::filesystem::path& path, const std::string& why) { broken(path.string(), why); }
std::string value_of(const std::string& header, const std::string& key) {
    const auto at = header.find("'" + key + "'");
    if (at == std::string::npos) return {};
    auto start = header.find(':', at) + 1;
    while (start < header.size() && header[start] == ' ') ++start;
    if (header[start] == '(') return header.substr(start, header.find(')', start) - start + 1);
    if (header[start] == '\'') return header.substr(start + 1, header.find('\'', start + 1) - start - 1);
    auto end = header.find(',', start);
    return header.substr(start, end - start);
}
}  // namespace

namespace {
// The dict of a header: dtype, order and shape; the data follows at `data_at`.
struct Header {
    char order = '<';
    Scalar type = Scalar::F8;
    std::vector<std::size_t> shape;
    std::size_t data_at = 0;
};

Header parse_header(std::span<const std::byte> bytes, const std::string& where) {
    const auto* raw = reinterpret_cast<const char*>(bytes.data());
    if (bytes.size() < 10 || std::memcmp(raw, "\x93NUMPY", 6) != 0) broken(where, "not a .npy file");
    const auto* u = reinterpret_cast<const unsigned char*>(raw);
    std::size_t length = 0, at = 0;
    if (u[6] == 1) {
        length = u[8] | (u[9] << 8), at = 10;
    } else {
        if (bytes.size() < 12) broken(where, "header cut short");
        length = u[8] | (u[9] << 8) | (u[10] << 16) | (static_cast<std::size_t>(u[11]) << 24), at = 12;
    }
    if (bytes.size() < at + length) broken(where, "header cut short");
    const std::string header(raw + at, length);
    Header out;
    out.data_at = at + length;
    const std::string descr = value_of(header, "descr");
    if (descr.size() < 3) broken(where, "no simple dtype (descr " + descr + ")");
    out.order = descr[0];
    const auto type = from_numpy_code(descr.substr(1));
    if (!type || (out.order != '<' && out.order != '>' && out.order != '|' && out.order != '=')) broken(where, "unsupported dtype " + descr);
    out.type = *type;
    if (value_of(header, "fortran_order").rfind("True", 0) == 0) broken(where, "Fortran-ordered arrays are not supported");
    const std::string shape = value_of(header, "shape");
    for (std::size_t i = 1; i < shape.size();) {
        while (i < shape.size() && (shape[i] == ' ' || shape[i] == ',')) ++i;
        if (i >= shape.size() || shape[i] == ')') break;
        std::size_t used = 0;
        out.shape.push_back(std::stoull(shape.substr(i), &used));
        i += used;
    }
    return out;
}

NpyArray finish(const Header& header, memory::Category category) {
    NpyArray out;
    out.type = header.type, out.shape = header.shape;
    out.data = memory::Buffer<std::byte>::uninitialized(out.count() * size_of(out.type), category);
    return out;
}

void swap_if_big_endian(NpyArray& array, char order) {
    const std::size_t width = size_of(array.type);
    if (order == '>' && width > 1)
        for (std::size_t i = 0; i < array.count(); ++i) std::reverse(array.data.data() + i * width, array.data.data() + (i + 1) * width);
}
}  // namespace

NpyArray read_npy(const std::filesystem::path& path, memory::Category category) {
    std::ifstream in(path, std::ios::binary);
    if (!in) broken(path, "cannot open");
    std::string head(12, '\0');  // enough for the fixed part; the dict is read next
    in.read(head.data(), 12);
    head.resize(static_cast<std::size_t>(in.gcount()));
    if (head.size() < 10) broken(path, "not a .npy file");
    const auto* u = reinterpret_cast<const unsigned char*>(head.data());
    const std::size_t length = u[6] == 1 ? (u[8] | (u[9] << 8)) : (u[8] | (u[9] << 8) | (u[10] << 16) | (static_cast<std::size_t>(u[11]) << 24));
    const std::size_t total = (u[6] == 1 ? 10 : 12) + length;
    std::string whole = head;
    whole.resize(std::max(total, head.size()));
    if (total > head.size()) in.read(whole.data() + head.size(), static_cast<std::streamsize>(total - head.size()));
    const auto header = parse_header(std::as_bytes(std::span<const char>(whole.data(), whole.size())), path.string());
    auto out = finish(header, category);
    // the bytes read past the dict (version 1 headers are 10 bytes long, 2 of them may be data already)
    const std::size_t early = whole.size() > header.data_at ? whole.size() - header.data_at : 0;
    std::memcpy(out.data.data(), whole.data() + header.data_at, std::min(early, out.data.size()));
    if (out.data.size() > early &&
        !in.read(reinterpret_cast<char*>(out.data.data()) + early, static_cast<std::streamsize>(out.data.size() - early)))
        broken(path, "data cut short");
    swap_if_big_endian(out, header.order);
    return out;
}

NpyArray parse_npy(std::span<const std::byte> bytes, const std::string& where, memory::Category category) {
    const auto header = parse_header(bytes, where);
    auto out = finish(header, category);
    if (bytes.size() < header.data_at + out.data.size()) broken(where, "data cut short");
    if (out.data.size()) std::memcpy(out.data.data(), bytes.data() + header.data_at, out.data.size());
    swap_if_big_endian(out, header.order);
    return out;
}

void write_npy_xyz(std::ostream& out, std::size_t rows, const double* values) { write_npy_matrix(out, rows, 3, Scalar::F8, values); }

void write_npy_matrix(std::ostream& out, std::size_t rows, std::size_t columns, Scalar type, const void* values) {
    const std::size_t shape[2] = {rows, columns};
    write_npy(out, shape, type, values);
}

void write_npy(std::ostream& out, std::span<const std::size_t> shape, Scalar type, const void* values) {
    write_npy_header(out, shape, type);
    std::size_t count = 1;
    for (const auto extent : shape) count *= extent;
    out.write(reinterpret_cast<const char*>(values), static_cast<std::streamsize>(count * size_of(type)));
}

void write_npy_header(std::ostream& out, std::span<const std::size_t> shape, Scalar type) {
    // numpy.lib.format: the dict, room for the first axis to grow to 21 digits, padding to 64 bytes, newline.
    const std::string descr = (size_of(type) == 1 ? "|" : "<") + std::string(numpy_code(type));
    std::string dims = "(";
    for (std::size_t i = 0; i < shape.size(); ++i) dims += (i ? ", " : "") + std::to_string(shape[i]);
    dims += shape.size() == 1 ? ",)" : ")";
    std::string header = "{'descr': '" + descr + "', 'fortran_order': False, 'shape': " + dims + ", }";
    if (!shape.empty()) header.append(21 - std::to_string(shape[0]).size(), ' ');
    const std::size_t used = 10 + header.size() + 1;
    header.append((64 - used % 64) % 64, ' ');
    header += '\n';
    out.write("\x93NUMPY\x01\x00", 8);
    const unsigned char length[2] = {static_cast<unsigned char>(header.size() & 0xFF), static_cast<unsigned char>(header.size() >> 8)};
    out.write(reinterpret_cast<const char*>(length), 2);
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
}

}  // namespace mapbarber::io
