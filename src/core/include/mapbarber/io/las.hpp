// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// LAS and LAZ point files (formats._read_las / _save_las of the Python version, which uses laspy).
//
// LAS is read and written here: versions 1.0 to 1.4, point formats 0 to 10, extra bytes (scaled ones become
// float64, arrays and undocumented bytes are skipped, as in Python). Fields are named and typed as laspy names them,
// in its order. LAZ goes through the LASzip library when the program was built with it (laz_supported()); the
// records are the same bytes either way.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

#include "mapbarber/io/record_table.hpp"

namespace mapbarber::io {

bool laz_supported() noexcept;

// Throws std::runtime_error for damaged files, and for LAZ without LASzip.
RecordTable read_las(const std::filesystem::path& path);
// As Python's _save_las: the point format, version, scales and offsets of the file the table came from, else format
// 6, version 1.4, scales 0.001 and offsets at the floor of the smallest coordinates. Fields the format knows go to
// its own dimensions, other numeric fields become extra bytes, and the class field (label, …) becomes the
// classification: a class the format cannot hold is written as 1, "unclassified".
void write_las(std::ostream& out, const RecordTable& table, bool compressed);

// The parts of a LAS or LAZ file, with the points uncompressed — for comparing files by what they hold.
struct LasParts {
    std::vector<std::byte> header;  // the public header block as stored (a LAZ file's point format has bit 7 set)
    struct Vlr {
        std::string user;
        std::uint16_t record = 0;
        std::string description;
        std::vector<std::byte> data;
    };
    std::vector<Vlr> vlrs;
    int format = 0;
    std::size_t record_length = 0, count = 0;
    std::vector<std::byte> records;  // count * record_length bytes
};
LasParts read_las_parts(const std::filesystem::path& path);

}  // namespace mapbarber::io
