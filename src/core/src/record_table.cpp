// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/record_table.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <unordered_set>

namespace mapbarber::io {

RecordTable::RecordTable(std::vector<Field> fields, std::size_t rows, memory::Category category)
    : fields_(std::move(fields)), rows_(rows) {
    std::unordered_set<std::string> seen;
    for (auto& field : fields_) {
        if (!seen.insert(field.name).second) throw std::runtime_error("field '" + field.name + "' appears twice");
        field.offset = record_size_;
        record_size_ += field.bytes();
    }
    data_ = memory::Buffer<std::byte>::zeros(rows_ * record_size_, category);
    index_axes();
}

void RecordTable::index_axes() {
    for (int axis = 0; axis < 3; ++axis) {
        const Field* field = find(std::string(1, static_cast<char>('x' + axis)));
        if (field == nullptr && !fields_.empty()) throw std::runtime_error("point records need x, y and z fields");
        if (field != nullptr) axes_[axis] = static_cast<std::size_t>(field - fields_.data());
    }
}

RecordTable::RecordTable(std::vector<Field> fields, memory::Buffer<std::byte> records) : RecordTable(std::move(fields), 0) {
    if (!record_size_ || records.size() % record_size_) throw std::runtime_error("the data does not hold whole records");
    rows_ = records.size() / record_size_, data_ = std::move(records);
}

RecordTable RecordTable::clone() const {
    RecordTable out;
    out.fields_ = fields_;
    out.rows_ = rows_;
    out.record_size_ = record_size_;
    out.data_ = data_.clone();
    out.precise_ = precise_.clone();
    out.synthetic = synthetic;
    out.pcd = pcd;
    out.las = las;
    out.ply_elements = ply_elements;
    out.index_axes();
    return out;
}

RecordTable RecordTable::take(std::span<const std::uint32_t> rows) const {
    RecordTable out;
    out.fields_ = fields_, out.rows_ = rows.size(), out.record_size_ = record_size_;
    out.data_ = memory::Buffer<std::byte>::uninitialized(rows.size() * record_size_, memory::Category::Points);
    for (std::size_t k = 0; k < rows.size(); ++k) std::copy_n(record(rows[k]), record_size_, out.data_.data() + k * record_size_);
    if (!precise_.empty()) {
        out.precise_ = memory::Buffer<double>::uninitialized(3 * rows.size(), memory::Category::Points);
        for (std::size_t k = 0; k < rows.size(); ++k) std::copy_n(precise_.data() + 3 * std::size_t{rows[k]}, 3, out.precise_.data() + 3 * k);
    }
    out.synthetic = synthetic, out.pcd = pcd, out.las = las, out.ply_elements = ply_elements;
    out.index_axes();
    return out;
}

RecordTable RecordTable::woven(const memory::BitSet& from_first, const RecordTable& first, const RecordTable& second) {
    const bool alike = first.record_size_ == second.record_size_ && first.precise_.empty() == second.precise_.empty() &&
                       std::equal(first.fields_.begin(), first.fields_.end(), second.fields_.begin(), second.fields_.end(), [](const Field& a, const Field& b) {
                           return a.name == b.name && a.type == b.type && a.count == b.count && a.offset == b.offset;
                       });
    const std::size_t here = from_first.count();
    if (!alike || here != first.rows_ || from_first.size() - here != second.rows_) throw std::runtime_error("the parts of a table do not fit together");
    RecordTable out;
    out.fields_ = first.fields_, out.rows_ = from_first.size(), out.record_size_ = first.record_size_;
    out.data_ = memory::Buffer<std::byte>::uninitialized(out.rows_ * out.record_size_, memory::Category::Points);
    if (!first.precise_.empty()) out.precise_ = memory::Buffer<double>::uninitialized(3 * out.rows_, memory::Category::Points);
    std::size_t next[2] = {0, 0};
    for (std::size_t row = 0; row < out.rows_; ++row) {
        const bool is_first = from_first.test(row);
        const RecordTable& from = is_first ? first : second;
        const std::size_t at = next[is_first ? 0 : 1]++;
        std::copy_n(from.record(at), out.record_size_, out.record(row));
        if (!out.precise_.empty()) std::copy_n(from.precise_.data() + 3 * at, 3, out.precise_.data() + 3 * row);
    }
    out.synthetic = first.synthetic, out.pcd = first.pcd, out.las = first.las, out.ply_elements = first.ply_elements;
    out.index_axes();
    return out;
}

const Field* RecordTable::find(std::string_view name) const noexcept {
    for (const auto& field : fields_)
        if (field.name == name) return &field;
    return nullptr;
}

RecordTable coordinates_only(std::size_t rows) {
    RecordTable table({{"x", Scalar::F8}, {"y", Scalar::F8}, {"z", Scalar::F8}}, rows);
    table.synthetic = true;
    return table;
}

namespace {
constexpr std::string_view kClassFields[] = {"label", "labels", "class", "classification", "semantic", "category",
                                             "scalar_classification", "scalar_label"};
constexpr std::string_view kInstanceFields[] = {"instance", "instance_id", "instances", "object", "object_id",
                                                "scalar_instance"};

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

template <std::size_t N>
const Field* first_named(const RecordTable& table, const std::string_view (&names)[N]) noexcept {
    for (const auto wanted : names)
        for (const auto& field : table.fields())
            if (field.count == 1 && lowered(field.name) == wanted) return &field;
    return nullptr;
}

double clipped(double value, double high) noexcept {  // np.clip(np.nan_to_num(value), 0, high)
    if (std::isnan(value)) return 0;
    return std::clamp(value, 0.0, high);
}
}  // namespace

std::pair<const Field*, const Field*> label_fields(const RecordTable& table) noexcept {
    if (table.synthetic) return {nullptr, nullptr};
    return {first_named(table, kClassFields), first_named(table, kInstanceFields)};
}

Labels table_labels(const RecordTable& table) {
    Labels out;
    const auto [cls_field, inst_field] = label_fields(table);
    if (cls_field) {
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(table.size(), memory::Category::Labels);
        for (std::size_t i = 0; i < table.size(); ++i)
            out.cls[i] = static_cast<std::uint16_t>(clipped(table.get(i, *cls_field), 65535.0));
    }
    if (inst_field) {
        out.inst = memory::Buffer<std::uint32_t>::uninitialized(table.size(), memory::Category::Labels);
        for (std::size_t i = 0; i < table.size(); ++i)
            out.inst[i] = static_cast<std::uint32_t>(clipped(table.get(i, *inst_field), 4294967295.0));
    }
    return out;
}

RecordTable with_labels(const RecordTable& source, std::span<const std::uint16_t> cls, std::span<const std::uint32_t> inst) {
    // A synthetic table becomes float32 x y z first, as formats._xyz_table does.
    RecordTable base;
    if (source.synthetic) {
        base = RecordTable({{"x", Scalar::F4}, {"y", Scalar::F4}, {"z", Scalar::F4}}, source.size());
        for (std::size_t i = 0; i < source.size(); ++i)
            for (int axis = 0; axis < 3; ++axis) base.set(i, base.fields()[axis], source.coordinate(i, axis));
    }
    const RecordTable& table = source.synthetic ? base : source;
    auto [cls_field, inst_field] = label_fields(table);
    const bool any_object = std::any_of(inst.begin(), inst.end(), [](std::uint32_t v) { return v != 0; });
    std::vector<Field> fields = table.fields();
    if (!cls_field) fields.push_back({"label", Scalar::U2});
    if (!inst_field && !inst.empty() && any_object) fields.push_back({"instance", Scalar::U4});
    RecordTable out(fields, table.size(), memory::Category::Points);
    out.pcd = table.pcd;
    out.las = table.las;
    out.ply_elements = table.ply_elements;
    for (std::size_t i = 0; i < table.size(); ++i) std::memcpy(out.record(i), table.record(i), table.record_size());
    if (table.has_precise_coordinates()) {
        auto xyz = memory::Buffer<double>::uninitialized(3 * table.size(), memory::Category::Points);
        for (std::size_t i = 0; i < table.size(); ++i)
            for (int axis = 0; axis < 3; ++axis) xyz[3 * i + axis] = table.coordinate(i, axis);
        out.keep_precise_coordinates(std::move(xyz));
    }
    std::tie(cls_field, inst_field) = label_fields(out);
    if (cls_field->name == "classification" && cls_field->type != Scalar::F4 && cls_field->type != Scalar::F8) {
        // LAS: a class the field cannot hold becomes 1, "unclassified", instead of wrapping around
        const double top = cls_field->type == Scalar::U1 ? 255 : cls_field->type == Scalar::I1 ? 127 : cls_field->type == Scalar::I2 ? 32767 : 65535;
        for (std::size_t i = 0; i < out.size(); ++i) out.set(i, *cls_field, cls[i] <= top ? cls[i] : 1);
    } else {
        for (std::size_t i = 0; i < out.size(); ++i) out.set(i, *cls_field, cls[i]);
    }
    if (inst_field && !inst.empty())
        for (std::size_t i = 0; i < out.size(); ++i) out.set(i, *inst_field, inst[i]);
    return out;
}

}  // namespace mapbarber::io
