// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/las.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>

#include "laz.hpp"

namespace mapbarber::io {

namespace fs = std::filesystem;

bool laz_supported() noexcept { return laz::available(); }

namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

template <class T>
T take(const std::byte* at) {
    T value;
    std::memcpy(&value, at, sizeof value);
    return value;
}
template <class T>
void put(std::byte* at, T value) {
    std::memcpy(at, &value, sizeof value);
}

// ---- point formats: laspy's dimensions in laspy's order, without X Y Z

struct Dim {
    std::string name;
    Scalar type;                 // as stored; bit fields: U1
    std::size_t at = 0;          // byte in the record
    int bit = 0, bits = 0;       // bit fields: first bit and width; 0 for whole fields
    bool scaled = false;         // extra bytes with a scale or an offset: float64 in the table
    double scale = 1, offset = 0;
};

std::size_t standard_size(int format) {
    static constexpr std::size_t sizes[] = {20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
    if (format < 0 || format > 10) fail("LAS point format " + std::to_string(format) + " does not exist");
    return sizes[format];
}

std::vector<Dim> standard_dims(int f) {
    std::vector<Dim> d;
    d.push_back({"intensity", Scalar::U2, 12});
    if (f < 6) {
        d.push_back({"return_number", Scalar::U1, 14, 0, 3});
        d.push_back({"number_of_returns", Scalar::U1, 14, 3, 3});
        d.push_back({"scan_direction_flag", Scalar::U1, 14, 6, 1});
        d.push_back({"edge_of_flight_line", Scalar::U1, 14, 7, 1});
        d.push_back({"classification", Scalar::U1, 15, 0, 5});
        d.push_back({"synthetic", Scalar::U1, 15, 5, 1});
        d.push_back({"key_point", Scalar::U1, 15, 6, 1});
        d.push_back({"withheld", Scalar::U1, 15, 7, 1});
        d.push_back({"scan_angle_rank", Scalar::I1, 16});
        d.push_back({"user_data", Scalar::U1, 17});
        d.push_back({"point_source_id", Scalar::U2, 18});
    } else {
        d.push_back({"return_number", Scalar::U1, 14, 0, 4});
        d.push_back({"number_of_returns", Scalar::U1, 14, 4, 4});
        d.push_back({"synthetic", Scalar::U1, 15, 0, 1});
        d.push_back({"key_point", Scalar::U1, 15, 1, 1});
        d.push_back({"withheld", Scalar::U1, 15, 2, 1});
        d.push_back({"overlap", Scalar::U1, 15, 3, 1});
        d.push_back({"scanner_channel", Scalar::U1, 15, 4, 2});
        d.push_back({"scan_direction_flag", Scalar::U1, 15, 6, 1});
        d.push_back({"edge_of_flight_line", Scalar::U1, 15, 7, 1});
        d.push_back({"classification", Scalar::U1, 16});
        d.push_back({"user_data", Scalar::U1, 17});
        d.push_back({"scan_angle", Scalar::I2, 18});
        d.push_back({"point_source_id", Scalar::U2, 20});
    }
    const bool gps = f == 1 || f >= 3;
    const std::size_t gps_at = f >= 6 ? 22 : 20;
    if (gps) d.push_back({"gps_time", Scalar::F8, gps_at});
    const std::size_t rgb_at = f == 2 ? 20 : (f == 3 || f == 5) ? 28 : 30;
    if (f == 2 || f == 3 || f == 5 || f == 7 || f == 8 || f == 10) {
        d.push_back({"red", Scalar::U2, rgb_at});
        d.push_back({"green", Scalar::U2, rgb_at + 2});
        d.push_back({"blue", Scalar::U2, rgb_at + 4});
    }
    if (f == 8 || f == 10) d.push_back({"nir", Scalar::U2, 36});
    const std::size_t wave = f == 4 ? 28 : f == 5 ? 34 : f == 9 ? 30 : 38;
    if (f == 4 || f == 5 || f == 9 || f == 10) {
        d.push_back({"wavepacket_index", Scalar::U1, wave});
        d.push_back({"wavepacket_offset", Scalar::U8, wave + 1});
        d.push_back({"wavepacket_size", Scalar::U4, wave + 9});
        d.push_back({"return_point_wave_location", Scalar::F4, wave + 13});
        d.push_back({"x_t", Scalar::F4, wave + 17});
        d.push_back({"y_t", Scalar::F4, wave + 21});
        d.push_back({"z_t", Scalar::F4, wave + 25});
    }
    return d;
}

// Extra-bytes data types 1 to 10 (LAS 1.4 R15, table 24); 0 is undocumented bytes; 11 to 30 are deprecated arrays.
constexpr Scalar kExtraTypes[] = {Scalar::U1, Scalar::I1, Scalar::U2, Scalar::I2, Scalar::U4, Scalar::I4, Scalar::U8, Scalar::I8, Scalar::F4, Scalar::F8};
int extra_type_number(Scalar type) {
    for (int k = 0; k < 10; ++k)
        if (kExtraTypes[k] == type) return k + 1;
    return 0;
}

// ---- reading the header and the VLRs

struct Header {
    std::vector<std::byte> raw;
    int major = 1, minor = 2, format = 0;
    bool compressed = false;
    std::uint32_t offset = 0;
    std::size_t record_length = 0;
    std::uint64_t count = 0;
    double scales[3] = {}, offsets[3] = {};
    std::vector<LasParts::Vlr> vlrs;
};

Header read_header(std::istream& in, const fs::path& path) {
    Header h;
    h.raw.resize(227);
    in.read(reinterpret_cast<char*>(h.raw.data()), 227);
    if (in.gcount() != 227 || std::memcmp(h.raw.data(), "LASF", 4) != 0) fail("not a LAS file: " + path.string());
    const auto* b = h.raw.data();
    h.major = static_cast<int>(take<std::uint8_t>(b + 24)), h.minor = static_cast<int>(take<std::uint8_t>(b + 25));
    const auto size = take<std::uint16_t>(b + 94);
    if (h.major != 1 || h.minor > 4 || size < 227) fail("LAS version " + std::to_string(h.major) + "." + std::to_string(h.minor) + " is not supported: " + path.string());
    h.raw.resize(size);
    in.read(reinterpret_cast<char*>(h.raw.data() + 227), size - 227);
    if (in.gcount() != size - 227) fail("the LAS header is cut short: " + path.string());
    b = h.raw.data();
    h.offset = take<std::uint32_t>(b + 96);
    const auto vlr_count = take<std::uint32_t>(b + 100);
    const auto id = take<std::uint8_t>(b + 104);
    h.compressed = (id & 0xC0) != 0;
    h.format = id & 0x3F;
    h.record_length = take<std::uint16_t>(b + 105);
    if (h.record_length < standard_size(h.format)) fail("LAS records are shorter than their point format: " + path.string());
    h.count = take<std::uint32_t>(b + 107);
    if (h.minor >= 4 && size >= 255) h.count = take<std::uint64_t>(b + 247);
    for (int a = 0; a < 3; ++a) h.scales[a] = take<double>(b + 131 + 8 * a), h.offsets[a] = take<double>(b + 155 + 8 * a);
    std::uint64_t at = size;
    for (std::uint32_t k = 0; k < vlr_count; ++k) {
        std::byte top[54];
        in.read(reinterpret_cast<char*>(top), 54);
        if (in.gcount() != 54 || at + 54 > h.offset) fail("the LAS VLRs are damaged: " + path.string());
        LasParts::Vlr vlr;
        vlr.user.assign(reinterpret_cast<const char*>(top + 2), strnlen(reinterpret_cast<const char*>(top + 2), 16));
        vlr.record = take<std::uint16_t>(top + 18);
        const auto length = take<std::uint16_t>(top + 20);
        vlr.description.assign(reinterpret_cast<const char*>(top + 22), strnlen(reinterpret_cast<const char*>(top + 22), 32));
        vlr.data.resize(length);
        in.read(reinterpret_cast<char*>(vlr.data.data()), length);
        if (in.gcount() != length || at + 54 + length > h.offset) fail("the LAS VLRs are damaged: " + path.string());
        at += 54 + length;
        h.vlrs.push_back(std::move(vlr));
    }
    return h;
}

// Standard dimensions, then the extra bytes the Extra Bytes VLR describes (laspy's dimension names).
std::vector<Dim> dims_of(const Header& h) {
    auto dims = standard_dims(h.format);
    std::size_t at = standard_size(h.format);
    for (const auto& vlr : h.vlrs) {
        if (vlr.user != "LASF_Spec" || vlr.record != 4) continue;
        for (std::size_t k = 0; k + 192 <= vlr.data.size(); k += 192) {
            const std::byte* e = vlr.data.data() + k;
            const int type = static_cast<int>(take<std::uint8_t>(e + 2));
            const int options = static_cast<int>(take<std::uint8_t>(e + 3));
            const std::string name(reinterpret_cast<const char*>(e + 4), strnlen(reinterpret_cast<const char*>(e + 4), 32));
            std::size_t size = 0;
            if (type == 0) size = static_cast<std::size_t>(options);
            else if (type <= 10) size = size_of(kExtraTypes[type - 1]);
            else if (type <= 30) size = size_of(kExtraTypes[(type - 1) % 10]) * (type <= 20 ? 2 : 3);
            else fail("unknown LAS extra-bytes type " + std::to_string(type));
            if (type >= 1 && type <= 10) {  // undocumented bytes and arrays are not one value a point: Python skips them
                Dim d{name, kExtraTypes[type - 1], at};
                if (options & 0x18) {
                    d.scaled = true;
                    d.scale = options & 0x08 ? take<double>(e + 112) : 1.0;
                    d.offset = options & 0x10 ? take<double>(e + 136) : 0.0;
                }
                dims.push_back(std::move(d));
            }
            at += size;
        }
    }
    if (at > h.record_length) fail("the LAS extra bytes do not fit the records");
    return dims;
}

void each_record(const fs::path& path, std::istream& in, const Header& h, const std::function<void(const std::byte*)>& each) {
    if (h.compressed) {
        laz::read(path, h.format, h.record_length, h.count, each);
        return;
    }
    in.seekg(static_cast<std::streamoff>(h.offset));
    constexpr std::size_t kChunk = 1 << 16;
    std::vector<std::byte> chunk(kChunk * h.record_length);
    for (std::uint64_t done = 0; done < h.count;) {
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(kChunk, h.count - done));
        in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(n * h.record_length));
        if (static_cast<std::size_t>(in.gcount()) != n * h.record_length) fail("the LAS file ends inside its points: " + path.string());
        for (std::size_t k = 0; k < n; ++k) each(chunk.data() + k * h.record_length);
        done += n;
    }
}

}  // namespace

LasParts read_las_parts(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::system_error(errno, std::generic_category(), "cannot open " + path.string());
    Header h = read_header(in, path);
    LasParts parts;
    parts.header = h.raw, parts.vlrs = h.vlrs, parts.format = h.format, parts.record_length = h.record_length;
    parts.count = static_cast<std::size_t>(h.count);
    parts.records.reserve(parts.count * parts.record_length);
    each_record(path, in, h, [&](const std::byte* r) { parts.records.insert(parts.records.end(), r, r + h.record_length); });
    return parts;
}

RecordTable read_las(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::system_error(errno, std::generic_category(), "cannot open " + path.string());
    const Header h = read_header(in, path);
    const auto dims = dims_of(h);
    std::vector<Field> fields = {{"x", Scalar::F8}, {"y", Scalar::F8}, {"z", Scalar::F8}};
    for (const auto& d : dims) fields.push_back({d.name, d.scaled ? Scalar::F8 : d.type});
    if (h.count > (std::uint64_t{1} << 40)) fail("the LAS file claims an impossible number of points: " + path.string());
    RecordTable table(fields, static_cast<std::size_t>(h.count), memory::Category::Points);
    std::vector<const Field*> targets;
    for (const auto& d : dims) targets.push_back(table.find(d.name));
    std::size_t row = 0;
    each_record(path, in, h, [&](const std::byte* r) {
        std::byte* out = table.record(row);
        for (int a = 0; a < 3; ++a) {
            const double value = static_cast<double>(take<std::int32_t>(r + 4 * a)) * h.scales[a] + h.offsets[a];  // laspy: X * scale + offset
            put(out + 8 * static_cast<std::size_t>(a), value);
        }
        for (std::size_t k = 0; k < dims.size(); ++k) {
            const Dim& d = dims[k];
            std::byte* to = out + targets[k]->offset;
            if (d.bits) {
                put(to, static_cast<std::uint8_t>((static_cast<unsigned>(take<std::uint8_t>(r + d.at)) >> d.bit) & ((1u << d.bits) - 1)));
            } else if (d.scaled) {
                put(to, load(r + d.at, d.type) * d.scale + d.offset);
            } else {
                std::memcpy(to, r + d.at, size_of(d.type));
            }
        }
        ++row;
    });
    LasLayout layout;
    layout.version = std::to_string(h.major) + "." + std::to_string(h.minor);
    layout.format = h.format;
    for (int a = 0; a < 3; ++a) layout.scales[a] = h.scales[a], layout.offsets[a] = h.offsets[a];
    table.las = layout;
    return table;
}

void write_las(std::ostream& out, const RecordTable& table, bool compressed) {
    const LasLayout layout = table.las.value_or(LasLayout{});
    const int format = layout.format;
    const auto dot = layout.version.find('.');
    const int major = std::stoi(layout.version.substr(0, dot)), minor = dot == std::string::npos ? 0 : std::stoi(layout.version.substr(dot + 1));
    if (major != 1 || minor < 0 || minor > 4) fail("LAS version " + layout.version + " cannot be written");
    if (format > 3 && minor < 3) fail("point format " + std::to_string(format) + " needs LAS 1.3 or newer");
    if (format > 5 && minor < 4) fail("point format " + std::to_string(format) + " needs LAS 1.4");
    const std::size_t n = table.size();
    double offsets[3];
    for (int a = 0; a < 3; ++a) {
        if (table.las) {
            offsets[a] = layout.offsets[a];
        } else {  // Python: the floor of the smallest coordinate
            double low = n ? std::numeric_limits<double>::infinity() : 0.0;
            for (std::size_t i = 0; i < n; ++i) low = std::min(low, table.coordinate(i, a));
            offsets[a] = std::floor(low);
        }
    }

    // What goes where: the format's own dimensions, extra bytes for other numeric fields, and the class.
    const auto known = standard_dims(format);
    std::vector<std::pair<const Field*, const Dim*>> own;
    std::vector<std::pair<const Field*, Dim>> extra;
    std::size_t at = standard_size(format);
    std::vector<std::string> names;
    if (!table.synthetic)
        for (const auto& field : table.fields())
            if (field.name != "x" && field.name != "y" && field.name != "z") names.push_back(field.name);
    for (const auto& name : names) {
        const Field* field = table.find(name);
        const auto found = std::find_if(known.begin(), known.end(), [&](const Dim& d) { return d.name == name; });
        if (found != known.end()) {
            if (name != "classification") own.emplace_back(field, &*found);
        } else if (field->count == 1) {
            extra.emplace_back(field, Dim{name, field->type, at});
            at += size_of(field->type);
        }
    }
    const std::size_t length = at;
    const Field* class_field = table.synthetic ? nullptr : label_fields(table).first;
    if (class_field && std::any_of(known.begin(), known.end(), [&](const Dim& d) { return d.name == class_field->name; }))
        class_field = table.find("classification");
    const Dim& class_dim = *std::find_if(known.begin(), known.end(), [](const Dim& d) { return d.name == "classification"; });
    const long fits = format >= 6 ? 256 : 32;  // point formats 0 to 5 keep the class in five bits
    const auto return_dim = std::find_if(known.begin(), known.end(), [](const Dim& d) { return d.name == "return_number"; });

    // One record; the first pass also checks every value and gathers the numbers for the header.
    std::int32_t low[3] = {0, 0, 0}, high[3] = {0, 0, 0};
    std::uint64_t by_return[15] = {};
    std::vector<double> extra_low(extra.size(), std::numeric_limits<double>::infinity()), extra_high(extra.size(), -std::numeric_limits<double>::infinity());
    std::vector<std::int64_t> whole_low(extra.size(), std::numeric_limits<std::int64_t>::max()), whole_high(extra.size(), std::numeric_limits<std::int64_t>::min());
    std::vector<std::uint64_t> unsigned_low(extra.size(), std::numeric_limits<std::uint64_t>::max()), unsigned_high(extra.size(), 0);
    const auto fill = [&](std::size_t i, std::byte* r, bool first) {
        std::memset(r, 0, length);
        for (int a = 0; a < 3; ++a) {
            const double scaled = std::nearbyint((table.coordinate(i, a) - offsets[a]) / layout.scales[a]);  // numpy.round: half to even
            if (!(scaled >= std::numeric_limits<std::int32_t>::min() && scaled <= std::numeric_limits<std::int32_t>::max()))
                fail("Values given do not fit after applying offset and scale");
            const auto whole = static_cast<std::int32_t>(scaled);
            put(r + 4 * a, whole);
            if (first) low[a] = i ? std::min(low[a], whole) : whole, high[a] = i ? std::max(high[a], whole) : whole;
        }
        for (const auto& [field, dim] : own) {
            if (dim->bits) {
                const double value = table.get(i, *field);
                const long limit = (1L << dim->bits) - 1;
                if (value > static_cast<double>(limit))
                    fail("value " + std::to_string(static_cast<long long>(value)) + " is greater than allowed (max: " + std::to_string(limit) + ")");
                std::byte scratch[8];
                store(scratch, Scalar::U1, value);  // numpy's cast to the field's unsigned bytes
                const auto bits = static_cast<unsigned>(take<std::uint8_t>(scratch)) & static_cast<unsigned>(limit);
                const auto old = static_cast<unsigned>(take<std::uint8_t>(r + dim->at));
                put(r + dim->at, static_cast<std::uint8_t>((old & ~(static_cast<unsigned>(limit) << dim->bit)) | bits << dim->bit));
            } else if (field->type == dim->type) {
                std::memcpy(r + dim->at, table.record(i) + field->offset, size_of(dim->type));
            } else {
                store(r + dim->at, dim->type, table.get(i, *field));
            }
        }
        if (class_field) {
            const double value = table.get(i, *class_field);
            const auto cls = value >= 0 && value < static_cast<double>(fits) ? static_cast<unsigned>(static_cast<long>(value)) : 1u;
            if (class_dim.bits) {
                const auto old = static_cast<unsigned>(take<std::uint8_t>(r + class_dim.at));
                put(r + class_dim.at, static_cast<std::uint8_t>((old & ~31u) | cls));
            } else {
                put(r + class_dim.at, static_cast<std::uint8_t>(cls));
            }
        }
        for (std::size_t k = 0; k < extra.size(); ++k) {
            const auto& [field, dim] = extra[k];
            std::memcpy(r + dim.at, table.record(i) + field->offset, size_of(dim.type));
            if (!first) continue;
            if (dim.type == Scalar::F4 || dim.type == Scalar::F8) {
                const double v = load(r + dim.at, dim.type);
                extra_low[k] = std::min(extra_low[k], v), extra_high[k] = std::max(extra_high[k], v);
            } else if (dim.type == Scalar::U8) {
                const auto v = take<std::uint64_t>(r + dim.at);
                unsigned_low[k] = std::min(unsigned_low[k], v), unsigned_high[k] = std::max(unsigned_high[k], v);
            } else {
                const auto v = static_cast<std::int64_t>(load(r + dim.at, dim.type));
                whole_low[k] = std::min(whole_low[k], v), whole_high[k] = std::max(whole_high[k], v);
            }
        }
        if (first) {
            const unsigned rn = (static_cast<unsigned>(take<std::uint8_t>(r + 14)) >> return_dim->bit) & ((1u << return_dim->bits) - 1);
            if (rn >= 1 && rn <= 15) ++by_return[rn - 1];
        }
    };
    std::vector<std::byte> record(length);
    for (std::size_t i = 0; i < n; ++i) fill(i, record.data(), true);

    // The Extra Bytes VLR: one 192-byte description per field, with its smallest and largest value.
    std::vector<LasParts::Vlr> vlrs;
    if (!extra.empty()) {
        LasParts::Vlr vlr{"LASF_Spec", 4, "Extra Bytes Record", std::vector<std::byte>(192 * extra.size())};
        for (std::size_t k = 0; k < extra.size(); ++k) {
            std::byte* e = vlr.data.data() + 192 * k;
            const Dim& dim = extra[k].second;
            put(e + 2, static_cast<std::uint8_t>(extra_type_number(dim.type)));
            put(e + 3, static_cast<std::uint8_t>(0x06));  // min and max are given
            std::memcpy(e + 4, dim.name.data(), std::min<std::size_t>(dim.name.size(), 32));
            if (n == 0) continue;
            if (dim.type == Scalar::F4 || dim.type == Scalar::F8) put(e + 64, extra_low[k]), put(e + 88, extra_high[k]);
            else if (dim.type == Scalar::U8) put(e + 64, unsigned_low[k]), put(e + 88, unsigned_high[k]);
            else put(e + 64, whole_low[k]), put(e + 88, whole_high[k]);
        }
        vlrs.push_back(std::move(vlr));
    }

    // The public header block, as laspy writes it.
    const std::size_t header_size = minor >= 4 ? 375 : minor == 3 ? 235 : 227;
    std::size_t vlr_bytes = 0;
    for (const auto& vlr : vlrs) vlr_bytes += 54 + vlr.data.size();
    std::vector<std::byte> h(header_size);
    std::byte* b = h.data();
    std::memcpy(b, "LASF", 4);
    put(b + 24, static_cast<std::uint8_t>(major)), put(b + 25, static_cast<std::uint8_t>(minor));
    std::memcpy(b + 26, "OTHER", 5);
    std::memcpy(b + 58, "MapBarber", 9);
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    put(b + 90, static_cast<std::uint16_t>(local.tm_yday + 1)), put(b + 92, static_cast<std::uint16_t>(local.tm_year + 1900));
    put(b + 94, static_cast<std::uint16_t>(header_size));
    put(b + 96, static_cast<std::uint32_t>(header_size + vlr_bytes));
    put(b + 100, static_cast<std::uint32_t>(vlrs.size()));
    put(b + 104, static_cast<std::uint8_t>(format));
    put(b + 105, static_cast<std::uint16_t>(length));
    if (minor < 4) {
        if (n > std::numeric_limits<std::uint32_t>::max()) fail("LAS " + layout.version + " holds at most 4294967295 points");
        put(b + 107, static_cast<std::uint32_t>(n));
        for (int k = 0; k < 5; ++k) put(b + 111 + 4 * k, static_cast<std::uint32_t>(by_return[k]));
    }
    for (int a = 0; a < 3; ++a) put(b + 131 + 8 * a, layout.scales[a]), put(b + 155 + 8 * a, offsets[a]);
    for (int a = 0; a < 3; ++a) {
        put(b + 179 + 16 * a, n ? static_cast<double>(high[a]) * layout.scales[a] + offsets[a] : 0.0);
        put(b + 187 + 16 * a, n ? static_cast<double>(low[a]) * layout.scales[a] + offsets[a] : 0.0);
    }
    if (minor >= 4) {
        put(b + 247, static_cast<std::uint64_t>(n));
        for (int k = 0; k < 15; ++k) put(b + 255 + 8 * k, by_return[k]);
    }

    if (compressed) {
        std::vector<laz::Vlr> zipped;
        for (const auto& vlr : vlrs) zipped.push_back({vlr.user, vlr.record, vlr.description, vlr.data});
        std::size_t i = 0;
        laz::write(out, h, zipped, n, [&](std::byte* r) { fill(i++, r, false); });
        return;
    }
    out.write(reinterpret_cast<const char*>(h.data()), static_cast<std::streamsize>(h.size()));
    for (const auto& vlr : vlrs) {
        std::byte top[54] = {};
        std::memcpy(top + 2, vlr.user.data(), std::min<std::size_t>(vlr.user.size(), 16));
        put(top + 18, vlr.record), put(top + 20, static_cast<std::uint16_t>(vlr.data.size()));
        std::memcpy(top + 22, vlr.description.data(), std::min<std::size_t>(vlr.description.size(), 32));
        out.write(reinterpret_cast<const char*>(top), 54);
        out.write(reinterpret_cast<const char*>(vlr.data.data()), static_cast<std::streamsize>(vlr.data.size()));
    }
    for (std::size_t i = 0; i < n; ++i) {
        fill(i, record.data(), false);
        out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(length));
    }
}

}  // namespace mapbarber::io
