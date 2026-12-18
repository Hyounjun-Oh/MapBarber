// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Feather files (version 2 = the Apache Arrow IPC file format), read without the Arrow library: Argoverse 2 keeps its
// LiDAR sweeps, poses and cuboids in them. The Python version reads them with pyarrow.
//
// Flat columns are read: integers, floating point (also half precision), booleans, dates and times as integers, text
// and binary (also dictionary-encoded). Buffers may be LZ4- or zstd-compressed, as pyarrow writes them by default.
// Nested columns (lists, structs, maps) are skipped; unions and view types are refused.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::io {

struct FeatherColumn {
    enum class Kind { Integer, Real, Text };
    std::string name;
    Kind kind = Kind::Real;
    std::vector<std::int64_t> integers;  // Integer: whole numbers, booleans as 0 / 1, dates and times as stored
    std::vector<double> reals;           // Real: half, single and double precision
    std::vector<std::string> texts;      // Text: text and binary
    // Empty rows (nulls) hold 0, NaN or "".

    std::size_t size() const noexcept;
    double number(std::size_t row) const;  // of an Integer or Real column
};

struct FeatherTable {
    std::size_t rows = 0;
    std::vector<FeatherColumn> columns;

    const FeatherColumn* find(std::string_view name) const noexcept;
    const FeatherColumn& at(std::string_view name) const;  // throws std::runtime_error naming the column
};

// Throws std::runtime_error for files that are not Feather version 2 or are damaged.
FeatherTable read_feather(const std::filesystem::path& path);

}  // namespace mapbarber::io
