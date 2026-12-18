// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Zip archives as NumPy uses them for .npz: read one entry (stored or deflated, zip64 sizes) and write deflated
// entries exactly as numpy.savez_compressed does through Python's zipfile (force_zip64, date 1980-01-01, rw-------).
#pragma once

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mapbarber/io/npy.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::io {

std::vector<std::string> zip_names(const std::filesystem::path& archive);
// Throws std::runtime_error for a missing entry, an unsupported compression or a broken archive.
memory::Buffer<std::byte> read_zip_entry(const std::filesystem::path& archive, std::string_view name,
                                         memory::Category category = memory::Category::Scratch);

struct ZipEntry {
    std::string name;
    std::span<const std::byte> data;
};
void write_zip_deflated(std::ostream& out, const std::vector<ZipEntry>& entries);

// numpy.load(path)[name] for a .npz archive.
NpyArray read_npz(const std::filesystem::path& path, std::string_view name, memory::Category category = memory::Category::Scratch);
struct NpzArray {
    std::string name;
    std::vector<std::size_t> shape;
    Scalar type;
    const void* values;
};
// numpy.savez_compressed(path, name=array, ...) for C-ordered arrays.
void write_npz_compressed(const std::filesystem::path& path, const std::vector<NpzArray>& arrays);
void write_npz_compressed(std::ostream& out, const std::vector<NpzArray>& arrays);
// The same for one array.
void write_npz_compressed(const std::filesystem::path& path, const std::string& name, std::span<const std::size_t> shape,
                          Scalar type, const void* values);

}  // namespace mapbarber::io
