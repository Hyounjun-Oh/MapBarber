// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The only place that talks to LASzip (its header puts `using namespace std` into the global namespace, so it stays
// in laz.cpp). Points cross this boundary as uncompressed LAS records.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

namespace mapbarber::io::laz {

bool available() noexcept;

// Calls `each` with every point record of a LAZ file, uncompressed (`record_length` bytes, LAS layout of `format`).
void read(const std::filesystem::path& path, int format, std::size_t record_length, std::uint64_t count,
          const std::function<void(const std::byte*)>& each);

struct Vlr {
    std::string user;
    std::uint16_t record = 0;
    std::string description;
    std::vector<std::byte> data;
};
// Writes a LAZ file: `header` is the public header block as an uncompressed LAS file would have it, `next` fills
// the record of each point in turn.
void write(std::ostream& out, std::span<const std::byte> header, const std::vector<Vlr>& vlrs, std::uint64_t count,
           const std::function<void(std::byte*)>& next);

}  // namespace mapbarber::io::laz
