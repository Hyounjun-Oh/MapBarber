// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/feather.hpp"

#include <lz4frame.h>
#include <zstd.h>

#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>

namespace mapbarber::io {

namespace fs = std::filesystem;

std::size_t FeatherColumn::size() const noexcept {
    return kind == Kind::Integer ? integers.size() : kind == Kind::Real ? reals.size() : texts.size();
}

double FeatherColumn::number(std::size_t row) const {
    if (kind == Kind::Integer) return static_cast<double>(integers.at(row));
    if (kind == Kind::Real) return reals.at(row);
    throw std::runtime_error("column '" + name + "' holds text, not numbers");
}

const FeatherColumn* FeatherTable::find(std::string_view name) const noexcept {
    for (const auto& column : columns)
        if (column.name == name) return &column;
    return nullptr;
}

const FeatherColumn& FeatherTable::at(std::string_view name) const {
    if (const auto* column = find(name)) return *column;
    throw std::runtime_error("the feather file has no column '" + std::string(name) + "'");
}

namespace {

[[noreturn]] void damaged(const std::string& what) { throw std::runtime_error("damaged feather file: " + what); }

// ---- flatbuffers, as far as the Arrow schema needs them (https://flatbuffers.dev/internals/)

class Flat {
public:
    Flat(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    template <class T>
    T get(std::size_t at) const {
        if (at > size_ || size_ - at < sizeof(T)) damaged("reads past its metadata");
        T value;
        std::memcpy(&value, data_ + at, sizeof(T));
        return value;
    }
    const std::uint8_t* bytes(std::size_t at, std::size_t n) const {
        if (at > size_ || size_ - at < n) damaged("reads past its metadata");
        return data_ + at;
    }

private:
    const std::uint8_t* data_;
    std::size_t size_;
};

struct Table {
    const Flat* flat = nullptr;
    std::size_t at = 0, vtable = 0;
    std::uint16_t vsize = 0;

    static Table on(const Flat& flat, std::size_t at) {
        const auto back = static_cast<std::int64_t>(at) - flat.get<std::int32_t>(at);
        if (back < 0) damaged("a table points outside");
        Table t{&flat, at, static_cast<std::size_t>(back), 0};
        t.vsize = flat.get<std::uint16_t>(t.vtable);
        return t;
    }
    std::size_t slot(int i) const {
        const std::size_t o = 4 + 2 * static_cast<std::size_t>(i);
        return o + 2 > vsize ? 0 : flat->get<std::uint16_t>(vtable + o);
    }
    template <class T>
    T scalar(int i, T fallback) const {
        const auto o = slot(i);
        return o ? flat->get<T>(at + o) : fallback;
    }
    std::size_t follow(std::size_t o) const { return at + o + flat->get<std::uint32_t>(at + o); }
    std::optional<Table> table(int i) const {
        const auto o = slot(i);
        if (!o) return std::nullopt;
        return on(*flat, follow(o));
    }
    // (first element, count) of a vector
    std::pair<std::size_t, std::uint32_t> vector(int i) const {
        const auto o = slot(i);
        if (!o) return {0, 0};
        const auto v = follow(o);
        return {v + 4, flat->get<std::uint32_t>(v)};
    }
    Table table_in(std::pair<std::size_t, std::uint32_t> v, std::size_t k) const {
        const std::size_t p = v.first + 4 * k;
        return on(*flat, p + flat->get<std::uint32_t>(p));
    }
    std::string string(int i) const {
        const auto [first, n] = vector(i);
        if (!n) return {};
        return {reinterpret_cast<const char*>(flat->bytes(first, n)), n};
    }
};

// ---- the Arrow schema (format/Schema.fbs, Message.fbs, File.fbs)

enum TypeId : std::uint8_t {
    kNull = 1, kInt = 2, kFloat = 3, kBinary = 4, kUtf8 = 5, kBool = 6, kDecimal = 7, kDate = 8, kTime = 9, kTimestamp = 10,
    kInterval = 11, kList = 12, kStruct = 13, kUnion = 14, kFixedBinary = 15, kFixedList = 16, kMap = 17, kDuration = 18,
    kLargeBinary = 19, kLargeUtf8 = 20, kLargeList = 21, kRunEnd = 22
};

struct Type {
    std::uint8_t id = 0;
    int bits = 0;  // of a value: integers, floats, dates, times, fixed binary
    bool is_signed = true;
};

struct Field {
    std::string name;
    Type type;
    std::optional<std::int64_t> dictionary;  // id, when the column holds indices into a dictionary
    Type index;                              // their type
    std::vector<Field> children;
};

Type type_of(std::uint8_t id, const std::optional<Table>& t) {
    Type type{id, 0, true};
    switch (id) {
        case kInt:
            type.bits = t ? t->scalar<std::int32_t>(0, 32) : 32, type.is_signed = t ? t->scalar<std::uint8_t>(1, 0) != 0 : true;
            break;
        case kFloat: type.bits = 16 << (t ? t->scalar<std::int16_t>(0, 0) : 0); break;  // HALF, SINGLE, DOUBLE
        case kDate: type.bits = t && t->scalar<std::int16_t>(0, 1) == 0 ? 32 : 64; break;  // DAY, MILLISECOND
        case kTime: type.bits = t ? t->scalar<std::int32_t>(1, 32) : 32; break;
        case kTimestamp:
        case kDuration: type.bits = 64; break;
        case kDecimal: type.bits = t ? t->scalar<std::int32_t>(2, 128) : 128; break;
        case kFixedBinary: type.bits = 8 * (t ? t->scalar<std::int32_t>(0, 0) : 0); break;
        case kInterval: type.bits = t && t->scalar<std::int16_t>(0, 0) == 0 ? 32 : t && t->scalar<std::int16_t>(0, 0) == 1 ? 64 : 128; break;
        default: break;
    }
    return type;
}

Field field_of(const Table& t) {
    Field f;
    f.name = t.string(0);
    f.type = type_of(t.scalar<std::uint8_t>(2, 0), t.table(3));
    if (const auto d = t.table(4)) {
        f.dictionary = d->scalar<std::int64_t>(0, 0);
        f.index = d->table(1) ? type_of(kInt, d->table(1)) : Type{kInt, 32, true};
    }
    const auto children = t.vector(5);
    for (std::size_t k = 0; k < children.second; ++k) f.children.push_back(field_of(t.table_in(children, k)));
    return f;
}

std::vector<Field> fields_of(const Table& schema) {
    if (schema.scalar<std::int16_t>(0, 0) != 0) throw std::runtime_error("big-endian feather files are not supported");
    std::vector<Field> fields;
    const auto v = schema.vector(1);
    for (std::size_t k = 0; k < v.second; ++k) fields.push_back(field_of(schema.table_in(v, k)));
    return fields;
}

// ---- record batches

struct Block {
    std::int64_t offset;
    std::int32_t meta;
    std::int64_t body;
};

std::vector<Block> blocks_of(const Flat& flat, const Table& footer, int i) {
    const auto [first, n] = footer.vector(i);
    std::vector<Block> out;
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t at = first + 24 * k;  // struct Block { long offset; int metaDataLength; (pad); long bodyLength; }
        out.push_back({flat.get<std::int64_t>(at), flat.get<std::int32_t>(at + 8), flat.get<std::int64_t>(at + 16)});
    }
    return out;
}

class Batch {
public:
    Batch(const std::string& file, const Table& batch, std::size_t body, std::size_t body_size)
        : file_(file), batch_(batch), body_(body), body_size_(body_size) {
        rows_ = batch.scalar<std::int64_t>(0, 0);
        nodes_ = batch.vector(1), buffers_ = batch.vector(2);
        if (const auto c = batch.table(3)) codec_ = c->scalar<std::int8_t>(0, 0);
    }
    std::int64_t rows() const noexcept { return rows_; }

    std::pair<std::int64_t, std::int64_t> node() {  // (length, null count)
        if (node_ >= nodes_.second) damaged("fewer column nodes than columns");
        const std::size_t at = nodes_.first + 16 * node_++;
        return {batch_.flat->get<std::int64_t>(at), batch_.flat->get<std::int64_t>(at + 8)};
    }
    // The next buffer, uncompressed.
    std::string buffer() {
        if (buffer_ >= buffers_.second) damaged("fewer buffers than columns need");
        const std::size_t at = buffers_.first + 16 * buffer_++;
        const auto offset = batch_.flat->get<std::int64_t>(at), length = batch_.flat->get<std::int64_t>(at + 8);
        if (offset < 0 || length < 0 || static_cast<std::size_t>(offset) > body_size_ || body_size_ - static_cast<std::size_t>(offset) < static_cast<std::size_t>(length))
            damaged("a buffer lies outside its record batch");
        if (body_ + static_cast<std::size_t>(offset) + static_cast<std::size_t>(length) > file_.size()) damaged("the file ends early");
        const char* data = file_.data() + body_ + offset;
        if (codec_ < 0 || length == 0) return {data, static_cast<std::size_t>(length)};
        if (length < 8) damaged("a compressed buffer without its length");
        std::int64_t size;
        std::memcpy(&size, data, 8);
        if (size == -1) return {data + 8, static_cast<std::size_t>(length - 8)};  // left uncompressed
        if (size < 0 || size > (std::int64_t{1} << 40)) damaged("a compressed buffer of impossible size");
        std::string out(static_cast<std::size_t>(size), '\0');
        if (codec_ == 1) {
            const auto got = ZSTD_decompress(out.data(), out.size(), data + 8, static_cast<std::size_t>(length - 8));
            if (ZSTD_isError(got) || got != out.size()) damaged("a zstd buffer does not unpack");
        } else if (codec_ == 0) {
            LZ4F_dctx* context = nullptr;
            if (LZ4F_isError(LZ4F_createDecompressionContext(&context, LZ4F_VERSION))) throw std::bad_alloc();
            const std::unique_ptr<LZ4F_dctx, decltype(&LZ4F_freeDecompressionContext)> keep(context, LZ4F_freeDecompressionContext);
            std::size_t done = 0, read = 0, left = 1;
            while (left != 0 && read < static_cast<std::size_t>(length - 8)) {
                std::size_t into = out.size() - done, from = static_cast<std::size_t>(length - 8) - read;
                left = LZ4F_decompress(context, out.data() + done, &into, data + 8 + read, &from, nullptr);
                if (LZ4F_isError(left)) damaged("an LZ4 buffer does not unpack");
                done += into, read += from;
                if (into == 0 && from == 0) break;
            }
            if (done != out.size()) damaged("an LZ4 buffer unpacks to the wrong size");
        } else {
            throw std::runtime_error("feather compression " + std::to_string(codec_) + " is not supported");
        }
        return out;
    }
    void skip(const Field& f);  // a column that is not read

private:
    const std::string& file_;
    Table batch_;
    std::size_t body_, body_size_;
    std::int64_t rows_ = 0;
    std::pair<std::size_t, std::uint32_t> nodes_, buffers_;
    std::size_t node_ = 0, buffer_ = 0;
    std::int8_t codec_ = -1;
};

int own_buffers(const Type& t) {
    switch (t.id) {
        case kNull:
        case kRunEnd: return 0;
        case kStruct:
        case kFixedList: return 1;
        case kBinary:
        case kUtf8:
        case kLargeBinary:
        case kLargeUtf8: return 3;
        case kUnion: throw std::runtime_error("feather columns of union type are not supported");
        default:
            if (t.id > kRunEnd) throw std::runtime_error("feather columns of view types are not supported");
            return 2;  // validity and values; lists and maps: validity and offsets
    }
}

void Batch::skip(const Field& f) {
    node();
    for (int b = own_buffers(f.dictionary ? f.index : f.type); b > 0; --b) ++buffer_;
    for (const auto& child : f.children) skip(child);
}

float half(std::uint16_t h) {
    const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
    const std::uint32_t exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
    if (exponent == 0) {
        const float value = std::ldexp(static_cast<float>(mantissa), -24);  // zero and subnormals
        return sign ? -value : value;
    }
    const std::uint32_t bits = exponent == 31 ? sign | 0x7f800000u | (mantissa << 13) : sign | ((exponent + 112) << 23) | (mantissa << 13);
    return std::bit_cast<float>(bits);
}

bool valid(const std::string& bitmap, std::int64_t row) {
    return bitmap.empty() || (static_cast<std::uint8_t>(bitmap[static_cast<std::size_t>(row) / 8]) >> (row % 8) & 1) != 0;
}

std::int64_t whole(const std::string& values, std::int64_t row, const Type& t) {
    const std::size_t width = static_cast<std::size_t>(t.bits / 8), at = static_cast<std::size_t>(row) * width;
    if (at + width > values.size()) damaged("a column is shorter than its batch");
    const char* p = values.data() + at;
    switch (t.bits) {
        case 8: return t.is_signed ? static_cast<std::int64_t>(static_cast<std::int8_t>(*p)) : static_cast<std::uint8_t>(*p);
        case 16: {
            std::uint16_t v;
            std::memcpy(&v, p, 2);
            return t.is_signed ? static_cast<std::int16_t>(v) : static_cast<std::int64_t>(v);
        }
        case 32: {
            std::uint32_t v;
            std::memcpy(&v, p, 4);
            return t.is_signed ? static_cast<std::int32_t>(v) : static_cast<std::int64_t>(v);
        }
        case 64: {
            std::int64_t v;
            std::memcpy(&v, p, 8);
            return v;
        }
        default: damaged("an integer of " + std::to_string(t.bits) + " bits");
    }
}

// Reads one column of `type` from the batch into `out` (appending `length` rows).
void read_values(Batch& batch, const Type& type, FeatherColumn& out) {
    const auto [length, nulls] = batch.node();
    std::string bitmap = batch.buffer();
    if (nulls == 0) bitmap.clear();
    if (bitmap.size() * 8 < static_cast<std::size_t>(nulls > 0 ? length : 0)) damaged("a validity bitmap is too short");
    switch (type.id) {
        case kInt:
        case kDate:
        case kTime:
        case kTimestamp:
        case kDuration: {
            if (out.kind != FeatherColumn::Kind::Integer) damaged("a column changes its type");
            const std::string values = batch.buffer();
            for (std::int64_t r = 0; r < length; ++r) out.integers.push_back(valid(bitmap, r) ? whole(values, r, type) : 0);
            return;
        }
        case kBool: {
            const std::string values = batch.buffer();
            if (values.size() * 8 < static_cast<std::size_t>(length)) damaged("a boolean column is too short");
            for (std::int64_t r = 0; r < length; ++r)
                out.integers.push_back(valid(bitmap, r) && (static_cast<std::uint8_t>(values[static_cast<std::size_t>(r) / 8]) >> (r % 8) & 1));
            return;
        }
        case kFloat: {
            const std::string values = batch.buffer();
            const std::size_t width = static_cast<std::size_t>(type.bits / 8);
            if (values.size() < static_cast<std::size_t>(length) * width) damaged("a column is shorter than its batch");
            for (std::int64_t r = 0; r < length; ++r) {
                const char* p = values.data() + static_cast<std::size_t>(r) * width;
                double v;
                if (width == 2) {
                    std::uint16_t h;
                    std::memcpy(&h, p, 2);
                    v = half(h);
                } else if (width == 4) {
                    float f;
                    std::memcpy(&f, p, 4);
                    v = f;
                } else {
                    std::memcpy(&v, p, 8);
                }
                out.reals.push_back(valid(bitmap, r) ? v : std::numeric_limits<double>::quiet_NaN());
            }
            return;
        }
        case kBinary:
        case kUtf8:
        case kLargeBinary:
        case kLargeUtf8: {
            const bool large = type.id == kLargeBinary || type.id == kLargeUtf8;
            const std::string offsets = batch.buffer(), data = batch.buffer();
            const std::size_t width = large ? 8 : 4;
            if (length > 0 && offsets.size() < static_cast<std::size_t>(length + 1) * width) damaged("text offsets are too short");
            const auto offset = [&](std::int64_t r) {
                std::int64_t v = 0;
                std::memcpy(&v, offsets.data() + static_cast<std::size_t>(r) * width, width);  // little-endian
                return large ? v : static_cast<std::int64_t>(static_cast<std::int32_t>(v));
            };
            for (std::int64_t r = 0; r < length; ++r) {
                const auto a = offset(r), b = offset(r + 1);
                if (a < 0 || b < a || static_cast<std::size_t>(b) > data.size()) damaged("text offsets point outside");
                out.texts.push_back(valid(bitmap, r) ? data.substr(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a)) : std::string());
            }
            return;
        }
        default: damaged("unexpected column type");
    }
}

bool readable(const Type& t) {
    switch (t.id) {
        case kInt: return t.bits == 8 || t.bits == 16 || t.bits == 32 || t.bits == 64;
        case kFloat: return t.bits == 16 || t.bits == 32 || t.bits == 64;
        case kDate:
        case kTime:
        case kTimestamp:
        case kDuration:
        case kBool:
        case kBinary:
        case kUtf8:
        case kLargeBinary:
        case kLargeUtf8: return true;
        default: return false;
    }
}

FeatherColumn::Kind kind_of(const Type& t) {
    if (t.id == kFloat) return FeatherColumn::Kind::Real;
    if (t.id == kBinary || t.id == kUtf8 || t.id == kLargeBinary || t.id == kLargeUtf8) return FeatherColumn::Kind::Text;
    return FeatherColumn::Kind::Integer;
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

FeatherTable read_feather(const fs::path& path) {
    const std::string file = read_file(path);
    if (file.size() >= 4 && file.compare(0, 4, "FEA1") == 0)
        throw std::runtime_error("Feather version 1 files are not supported (only version 2): " + path.string());
    if (file.size() < 18 || file.compare(0, 6, "ARROW1") != 0 || file.compare(file.size() - 6, 6, "ARROW1") != 0)
        throw std::runtime_error("not a feather file: " + path.string());
    std::int32_t footer_size;
    std::memcpy(&footer_size, file.data() + file.size() - 10, 4);
    if (footer_size <= 0 || static_cast<std::size_t>(footer_size) > file.size() - 18) damaged("its footer has an impossible size");
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(file.data());
    const Flat footer_flat(bytes + file.size() - 10 - footer_size, static_cast<std::size_t>(footer_size));
    const Table footer = Table::on(footer_flat, footer_flat.get<std::uint32_t>(0));
    const auto schema = footer.table(1);
    if (!schema) damaged("no schema");
    const auto fields = fields_of(*schema);

    // A message at a block: [0xFFFFFFFF] size, Message flatbuffer, then its body.
    const auto message = [&](const Block& block, std::uint8_t want) {
        if (block.offset < 0 || block.meta <= 0 || block.body < 0 || static_cast<std::size_t>(block.offset) + static_cast<std::size_t>(block.meta) > file.size() ||
            file.size() - static_cast<std::size_t>(block.offset) - static_cast<std::size_t>(block.meta) < static_cast<std::size_t>(block.body))
            damaged("a block lies outside the file");
        const std::size_t at = static_cast<std::size_t>(block.offset);
        std::uint32_t first;
        std::memcpy(&first, file.data() + at, 4);
        const std::size_t start = first == 0xFFFFFFFFu ? at + 8 : at + 4;
        const std::size_t size = static_cast<std::size_t>(block.meta) - (start - at);
        auto flat = std::make_unique<Flat>(bytes + start, size);
        const Table root = Table::on(*flat, flat->get<std::uint32_t>(0));
        if (root.scalar<std::uint8_t>(1, 0) != want) damaged("a block holds the wrong kind of message");
        const auto header = root.table(2);
        if (!header) damaged("a message without content");
        return std::pair{std::move(flat), *header};
    };

    std::map<std::int64_t, FeatherColumn> dictionaries;
    const std::function<const Field*(const std::vector<Field>&, std::int64_t)> dictionary_field = [&](const std::vector<Field>& list, std::int64_t id) -> const Field* {
        for (const auto& f : list) {
            if (f.dictionary == id) return &f;
            if (const auto* inner = dictionary_field(f.children, id)) return inner;
        }
        return nullptr;
    };
    for (const auto& block : blocks_of(footer_flat, footer, 2)) {
        auto [flat, header] = message(block, 2);  // DictionaryBatch { id; data: RecordBatch; isDelta }
        const auto id = header.scalar<std::int64_t>(0, 0);
        const auto data = header.table(1);
        if (!data) damaged("a dictionary without data");
        const Field* field = dictionary_field(fields, id);
        if (!field) damaged("a dictionary no column uses");
        Batch batch(file, *data, static_cast<std::size_t>(block.offset) + static_cast<std::size_t>(block.meta), static_cast<std::size_t>(block.body));
        auto& column = dictionaries[id];
        if (!header.scalar<std::uint8_t>(2, 0)) column = FeatherColumn{};
        if (!readable(field->type)) throw std::runtime_error("the dictionary of column '" + field->name + "' is of an unsupported type");
        column.kind = kind_of(field->type);
        read_values(batch, field->type, column);
    }

    FeatherTable table;
    for (const auto& f : fields) {
        const bool takes = f.dictionary ? readable(f.index) && f.index.id == kInt : readable(f.type);
        if (takes) table.columns.push_back({f.name, f.dictionary ? FeatherColumn::Kind::Integer : kind_of(f.type), {}, {}, {}});
    }
    for (const auto& block : blocks_of(footer_flat, footer, 3)) {
        auto [flat, header] = message(block, 3);
        Batch batch(file, header, static_cast<std::size_t>(block.offset) + static_cast<std::size_t>(block.meta), static_cast<std::size_t>(block.body));
        std::size_t c = 0;
        for (const auto& f : fields) {
            const bool takes = f.dictionary ? readable(f.index) && f.index.id == kInt : readable(f.type);
            if (!takes) {
                batch.skip(f);
                continue;
            }
            read_values(batch, f.dictionary ? f.index : f.type, table.columns[c++]);
        }
        table.rows += static_cast<std::size_t>(batch.rows());
    }

    // Dictionary-encoded columns: indices become the values they stand for.
    std::size_t c = 0;
    for (const auto& f : fields) {
        const bool takes = f.dictionary ? readable(f.index) && f.index.id == kInt : readable(f.type);
        if (!takes) continue;
        auto& column = table.columns[c++];
        if (!f.dictionary) continue;
        const auto found = dictionaries.find(*f.dictionary);
        if (found == dictionaries.end()) damaged("column '" + f.name + "' has no dictionary");
        const FeatherColumn& values = found->second;
        const std::vector<std::int64_t> indices = std::move(column.integers);
        column = FeatherColumn{f.name, values.kind, {}, {}, {}};
        for (const auto i : indices) {
            if (i < 0 || static_cast<std::size_t>(i) >= values.size()) damaged("column '" + f.name + "' points past its dictionary");
            const auto k = static_cast<std::size_t>(i);
            if (values.kind == FeatherColumn::Kind::Integer) column.integers.push_back(values.integers[k]);
            else if (values.kind == FeatherColumn::Kind::Real) column.reals.push_back(values.reals[k]);
            else column.texts.push_back(values.texts[k]);
        }
    }
    for (const auto& column : table.columns)
        if (column.size() != table.rows) damaged("column '" + column.name + "' does not have a value for every row");
    return table;
}

}  // namespace mapbarber::io
