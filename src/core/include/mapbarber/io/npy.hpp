// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// NumPy .npy arrays: read any numeric array; write a float64 (N, 3) array byte for byte as numpy.save does.
#pragma once

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

#include "mapbarber/io/scalar.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::io {

struct NpyArray {
    Scalar type = Scalar::F8;
    std::vector<std::size_t> shape;
    memory::Buffer<std::byte> data;  // C order, converted to little-endian
    std::size_t count() const noexcept;
    double value(std::size_t i) const noexcept { return load(data.data() + i * size_of(type), type); }
};

// Throws std::runtime_error for Fortran order, object or string arrays and broken files.
NpyArray read_npy(const std::filesystem::path& path, memory::Category category = memory::Category::Scratch);
// The same from the bytes of a .npy file (an entry of a .npz archive); `where` names it in errors.
NpyArray parse_npy(std::span<const std::byte> bytes, const std::string& where, memory::Category category = memory::Category::Scratch);

// numpy.save of a float64 array of shape (rows, 3) given row by row.
void write_npy_xyz(std::ostream& out, std::size_t rows, const double* values);
// numpy.save of a C-ordered (rows, columns) array of a little-endian scalar type.
void write_npy_matrix(std::ostream& out, std::size_t rows, std::size_t columns, Scalar type, const void* values);
// numpy.save of a C-ordered array of any shape.
void write_npy(std::ostream& out, std::span<const std::size_t> shape, Scalar type, const void* values);
void write_npy_header(std::ostream& out, std::span<const std::size_t> shape, Scalar type);

}  // namespace mapbarber::io
