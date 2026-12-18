// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Per-point records with every field a file holds — the C++ form of the Python version's NumPy record array.
//
// Records are packed (no padding) exactly like the NumPy dtypes the Python version builds, so a binary PCD body
// is the table's bytes. A table always has x, y and z. A "synthetic" table stands for Python's `table is None`:
// the file held coordinates only (text, .npy), kept as float64.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mapbarber/io/scalar.hpp"
#include "mapbarber/memory/bitset.hpp"
#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::io {

struct Field {
    std::string name;
    Scalar type = Scalar::F4;
    std::uint32_t count = 1;  // more than 1 for PCD array fields (normals, histograms)
    std::size_t offset = 0;   // filled in by the table
    std::size_t bytes() const noexcept { return size_of(type) * count; }
};

// What a LAS file said beyond its points (Python: the record array's "las" metadata), so that saving keeps it.
struct LasLayout {
    std::string version = "1.4";
    int format = 6;
    std::array<double, 3> scales{0.001, 0.001, 0.001};
    std::array<double, 3> offsets{0.0, 0.0, 0.0};
};

struct PcdLayout {
    std::string viewpoint = "0 0 0 1 0 0 0";
    std::size_t width = 0, height = 1;
};

class RecordTable {
public:
    RecordTable() = default;
    // Zero-filled records; throws std::runtime_error on a repeated field name.
    RecordTable(std::vector<Field> fields, std::size_t rows, memory::Category category = memory::Category::Points);

    // Records that are in memory already, side by side as the fields say: taken over, not copied.
    RecordTable(std::vector<Field> fields, memory::Buffer<std::byte> records);

    RecordTable(RecordTable&&) noexcept = default;
    RecordTable& operator=(RecordTable&&) noexcept = default;
    RecordTable clone() const;
    // The rows given, in that order, with every field.
    RecordTable take(std::span<const std::uint32_t> rows) const;
    // Row k comes from the next row of `first` where `from_first` is set, else from the next of `second`; throws
    // std::runtime_error when their fields or sizes do not fit.
    static RecordTable woven(const memory::BitSet& from_first, const RecordTable& first, const RecordTable& second);

    std::size_t size() const noexcept { return rows_; }
    std::size_t record_size() const noexcept { return record_size_; }
    const std::vector<Field>& fields() const noexcept { return fields_; }
    const Field* find(std::string_view name) const noexcept;
    bool has(std::string_view name) const noexcept { return find(name) != nullptr; }

    std::byte* record(std::size_t row) noexcept { return data_.data() + row * record_size_; }
    const std::byte* record(std::size_t row) const noexcept { return data_.data() + row * record_size_; }
    std::span<const std::byte> bytes() const noexcept { return data_.span(); }
    std::span<std::byte> bytes() noexcept { return data_.span(); }

    double get(std::size_t row, const Field& field, std::uint32_t item = 0) const noexcept {
        return load(record(row) + field.offset + item * size_of(field.type), field.type);
    }
    void set(std::size_t row, const Field& field, double value, std::uint32_t item = 0) noexcept {
        store(record(row) + field.offset + item * size_of(field.type), field.type, value);
    }
    // x, y or z of a row as double (axis 0, 1, 2): the float64 values a text file gave when the table keeps
    // them as float32 (Python keeps `xyz` and the table apart), else the table's own fields.
    double coordinate(std::size_t row, int axis) const noexcept {
        return precise_.empty() ? get(row, fields_[axes_[axis]], 0) : precise_[3 * row + axis];
    }
    void keep_precise_coordinates(memory::Buffer<double> xyz) noexcept { precise_ = std::move(xyz); }
    bool has_precise_coordinates() const noexcept { return !precise_.empty(); }

    bool synthetic = false;
    std::optional<PcdLayout> pcd;
    std::optional<LasLayout> las;
    std::optional<std::vector<std::string>> ply_elements;  // other PLY elements the file held (faces, …)

private:
    void index_axes();
    std::vector<Field> fields_;
    std::size_t rows_ = 0, record_size_ = 0;
    memory::Buffer<std::byte> data_;
    memory::Buffer<double> precise_;
    std::size_t axes_[3] = {0, 1, 2};  // positions of x, y, z in fields_
};

// A table of float64 x y z only, marked synthetic (Python: coordinates with `table is None`).
RecordTable coordinates_only(std::size_t rows);

// ---- labels kept inside point files (formats.label_fields / table_labels / with_labels)

std::pair<const Field*, const Field*> label_fields(const RecordTable& table) noexcept;

struct Labels {
    memory::Buffer<std::uint16_t> cls;
    memory::Buffer<std::uint32_t> inst;
};
// The class and object of every point stored in the table's own fields; empty buffers when it has none.
Labels table_labels(const RecordTable& table);
// A copy of the table carrying the labels: existing label fields are filled in, missing ones are added
// (label as uint16; instance as uint32, only when some object number is not 0). A LAS classification field gets 1,
// "unclassified", for a class it cannot hold.
RecordTable with_labels(const RecordTable& table, std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst);

}  // namespace mapbarber::io
