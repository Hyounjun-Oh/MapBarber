// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/zip.hpp"

#include <zlib.h>

#include <cstring>
#include <limits>
#include <ostream>
#include <sstream>
#include <stdexcept>

#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/memory/mapped_file.hpp"

namespace mapbarber::io {

namespace fs = std::filesystem;

namespace {
constexpr std::uint64_t kZip64Limit = (1ull << 31) - 1;  // zipfile.ZIP64_LIMIT
constexpr std::uint16_t kDosDate = (0 << 9) | (1 << 5) | 1;  // 1980-01-01, zipfile.ZipInfo's default date

[[noreturn]] void broken(const fs::path& archive, const std::string& why) { throw std::runtime_error(archive.string() + ": " + why); }

std::uint64_t le(const std::byte* p, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | static_cast<std::uint8_t>(p[i]);
    return v;
}

struct Entry {
    std::string name;
    std::uint16_t method = 0;
    std::uint64_t compressed = 0, size = 0, offset = 0;
};

std::vector<Entry> directory(const fs::path& archive, std::span<const std::byte> data) {
    if (data.size() < 22) broken(archive, "not a zip archive");
    std::size_t end = std::string::npos;  // end of central directory record, searched back over a comment
    for (std::size_t at = data.size() - 22 + 1; at-- > 0 && data.size() - at <= 22 + 65535;)
        if (le(data.data() + at, 4) == 0x06054b50) { end = at; break; }
    if (end == std::string::npos) broken(archive, "not a zip archive");
    std::uint64_t count = le(data.data() + end + 10, 2), size = le(data.data() + end + 12, 4), offset = le(data.data() + end + 16, 4);
    if ((count == 0xFFFF || offset == 0xFFFFFFFF || size == 0xFFFFFFFF) && end >= 20 && le(data.data() + end - 20, 4) == 0x07064b50) {
        const std::uint64_t record = le(data.data() + end - 20 + 8, 8);  // zip64 end of central directory
        if (record + 56 > data.size() || le(data.data() + record, 4) != 0x06064b50) broken(archive, "broken zip64 record");
        count = le(data.data() + record + 32, 8), size = le(data.data() + record + 40, 8), offset = le(data.data() + record + 48, 8);
    }
    if (offset + size > data.size()) broken(archive, "central directory out of the file");
    std::vector<Entry> out;
    std::uint64_t at = offset;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (at + 46 > data.size() || le(data.data() + at, 4) != 0x02014b50) broken(archive, "broken central directory");
        const std::byte* h = data.data() + at;
        Entry e;
        e.method = static_cast<std::uint16_t>(le(h + 10, 2));
        e.compressed = le(h + 20, 4), e.size = le(h + 24, 4), e.offset = le(h + 42, 4);
        const std::size_t name_length = le(h + 28, 2), extra_length = le(h + 30, 2), comment_length = le(h + 32, 2);
        if (at + 46 + name_length + extra_length + comment_length > data.size()) broken(archive, "broken central directory");
        e.name.assign(reinterpret_cast<const char*>(h + 46), name_length);
        for (const std::byte* x = h + 46 + name_length; x + 4 <= h + 46 + name_length + extra_length;) {
            const std::size_t id = le(x, 2), length = le(x + 2, 2);
            if (id == 1) {  // zip64: only the fields that are 0xFFFFFFFF in the record, in this order
                const std::byte* v = x + 4;
                if (e.size == 0xFFFFFFFF) e.size = le(v, 8), v += 8;
                if (e.compressed == 0xFFFFFFFF) e.compressed = le(v, 8), v += 8;
                if (e.offset == 0xFFFFFFFF) e.offset = le(v, 8);
            }
            x += 4 + length;
        }
        out.push_back(std::move(e));
        at += 46 + name_length + extra_length + comment_length;
    }
    return out;
}

void put(std::string& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out += static_cast<char>((value >> (8 * i)) & 0xFF);
}
}  // namespace

std::vector<std::string> zip_names(const fs::path& archive) {
    const auto file = memory::MappedFile::open(archive);
    std::vector<std::string> out;
    for (auto& e : directory(archive, file.bytes())) out.push_back(std::move(e.name));
    return out;
}

memory::Buffer<std::byte> read_zip_entry(const fs::path& archive, std::string_view name, memory::Category category) {
    const auto file = memory::MappedFile::open(archive);
    const auto data = file.bytes();
    for (const auto& e : directory(archive, data)) {
        if (e.name != name) continue;
        if (e.offset + 30 > data.size() || le(data.data() + e.offset, 4) != 0x04034b50) broken(archive, "broken local header");
        const std::uint64_t start = e.offset + 30 + le(data.data() + e.offset + 26, 2) + le(data.data() + e.offset + 28, 2);
        if (start + e.compressed > data.size()) broken(archive, "entry out of the file");
        auto out = memory::Buffer<std::byte>::uninitialized(e.size, category);
        if (e.method == 0) {
            if (e.compressed != e.size) broken(archive, "stored entry of the wrong size");
            if (e.size) std::memcpy(out.data(), data.data() + start, e.size);
        } else if (e.method == 8) {
            z_stream z{};
            if (inflateInit2(&z, -MAX_WBITS) != Z_OK) broken(archive, "zlib failed");
            std::uint64_t in_done = 0, out_done = 0;
            int status = Z_OK;
            while (status == Z_OK) {  // zlib counts in uInt, so feed and drain at most 1 GiB at a time
                const std::uint64_t in_step = std::min<std::uint64_t>(e.compressed - in_done, 1u << 30);
                const std::uint64_t out_step = std::min<std::uint64_t>(e.size - out_done, 1u << 30);
                z.next_in = reinterpret_cast<Bytef*>(const_cast<std::byte*>(data.data() + start + in_done));
                z.avail_in = static_cast<uInt>(in_step);
                z.next_out = reinterpret_cast<Bytef*>(out.data() + out_done);
                z.avail_out = static_cast<uInt>(out_step);
                status = inflate(&z, Z_NO_FLUSH);
                in_done += in_step - z.avail_in, out_done += out_step - z.avail_out;
                if (status == Z_BUF_ERROR && (in_done < e.compressed || out_done < e.size)) status = Z_OK;
                if (status == Z_OK && in_step == 0 && out_step == 0) break;
            }
            inflateEnd(&z);
            if (status != Z_STREAM_END || out_done != e.size) broken(archive, "entry " + e.name + " does not inflate");
        } else {
            broken(archive, "entry " + e.name + " uses compression method " + std::to_string(e.method));
        }
        return out;
    }
    broken(archive, "no entry " + std::string(name));
}

void write_zip_deflated(std::ostream& out, const std::vector<ZipEntry>& entries) {
    struct Done { std::string name; std::uint32_t crc; std::uint64_t compressed, size, offset; };
    std::vector<Done> done;
    std::uint64_t at = 0;
    for (const auto& entry : entries) {
        // deflate as zlib.compressobj(Z_DEFAULT_COMPRESSION, DEFLATED, -15) does, into a booked buffer
        z_stream z{};
        if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
            throw std::runtime_error("zlib failed");
        auto packed = memory::Buffer<std::byte>::uninitialized(deflateBound(&z, static_cast<uLong>(entry.data.size())), memory::Category::Scratch);
        z.next_in = reinterpret_cast<Bytef*>(const_cast<std::byte*>(entry.data.data()));
        z.avail_in = static_cast<uInt>(entry.data.size());
        z.next_out = reinterpret_cast<Bytef*>(packed.data());
        z.avail_out = static_cast<uInt>(packed.size());
        const int status = deflate(&z, Z_FINISH);
        const std::uint64_t compressed = z.total_out;
        deflateEnd(&z);
        if (status != Z_STREAM_END) throw std::runtime_error("zlib could not compress " + entry.name);
        const std::uint32_t crc = static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(entry.data.data()), static_cast<uInt>(entry.data.size())));
        std::string header;  // local header with a zip64 field (force_zip64), sizes in it
        put(header, 0x04034b50, 4), put(header, 45, 1), put(header, 0, 1), put(header, 0, 2), put(header, 8, 2);
        put(header, 0, 2), put(header, kDosDate, 2), put(header, crc, 4), put(header, 0xFFFFFFFF, 4), put(header, 0xFFFFFFFF, 4);
        put(header, entry.name.size(), 2), put(header, 20, 2);
        header += entry.name;
        put(header, 1, 2), put(header, 16, 2), put(header, entry.data.size(), 8), put(header, compressed, 8);
        out.write(header.data(), static_cast<std::streamsize>(header.size()));
        out.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(compressed));
        done.push_back({entry.name, crc, compressed, entry.data.size(), at});
        at += header.size() + compressed;
    }
    std::string central;
    for (const auto& d : done) {
        std::vector<std::uint64_t> extra;
        const bool big = d.size > kZip64Limit || d.compressed > kZip64Limit;
        if (big) extra.push_back(d.size), extra.push_back(d.compressed);
        if (d.offset > kZip64Limit) extra.push_back(d.offset);
        put(central, 0x02014b50, 4), put(central, 45, 1), put(central, 3, 1), put(central, 45, 1), put(central, 0, 1);
        put(central, 0, 2), put(central, 8, 2), put(central, 0, 2), put(central, kDosDate, 2), put(central, d.crc, 4);
        put(central, big ? 0xFFFFFFFF : d.compressed, 4), put(central, big ? 0xFFFFFFFF : d.size, 4);
        put(central, d.name.size(), 2), put(central, extra.empty() ? 0 : 4 + 8 * extra.size(), 2), put(central, 0, 2);
        put(central, 0, 2), put(central, 0, 2), put(central, 0600u << 16, 4), put(central, d.offset > kZip64Limit ? 0xFFFFFFFF : d.offset, 4);
        central += d.name;
        if (!extra.empty()) {
            put(central, 1, 2), put(central, 8 * extra.size(), 2);
            for (const auto v : extra) put(central, v, 8);
        }
    }
    const std::uint64_t count = done.size(), size = central.size(), offset = at;
    if (count > 0xFFFF || offset > kZip64Limit || size > kZip64Limit) {  // zip64 end record and locator
        put(central, 0x06064b50, 4), put(central, 44, 8), put(central, 45, 2), put(central, 45, 2), put(central, 0, 4), put(central, 0, 4);
        put(central, count, 8), put(central, count, 8), put(central, size, 8), put(central, offset, 8);
        put(central, 0x07064b50, 4), put(central, 0, 4), put(central, offset + size, 8), put(central, 1, 4);
    }
    put(central, 0x06054b50, 4), put(central, 0, 2), put(central, 0, 2), put(central, std::min<std::uint64_t>(count, 0xFFFF), 2);
    put(central, std::min<std::uint64_t>(count, 0xFFFF), 2), put(central, std::min<std::uint64_t>(size, 0xFFFFFFFF), 4);
    put(central, std::min<std::uint64_t>(offset, 0xFFFFFFFF), 4), put(central, 0, 2);
    out.write(central.data(), static_cast<std::streamsize>(central.size()));
}

NpyArray read_npz(const fs::path& path, std::string_view name, memory::Category category) {
    const auto bytes = read_zip_entry(path, std::string(name) + ".npy", memory::Category::Scratch);
    return parse_npy(bytes.span(), path.string() + "/" + std::string(name), category);
}

void write_npz_compressed(std::ostream& out, const std::vector<NpzArray>& arrays) {
    std::vector<memory::Buffer<std::byte>> files;  // header and values of each array in one booked buffer
    std::vector<ZipEntry> entries;
    for (const auto& array : arrays) {
        std::size_t count = 1;
        for (const auto extent : array.shape) count *= extent;
        std::ostringstream npy_head;
        write_npy_header(npy_head, array.shape, array.type);
        const std::string header = std::move(npy_head).str();
        auto bytes = memory::Buffer<std::byte>::uninitialized(header.size() + count * size_of(array.type), memory::Category::Scratch);
        std::memcpy(bytes.data(), header.data(), header.size());
        if (count) std::memcpy(bytes.data() + header.size(), array.values, count * size_of(array.type));
        files.push_back(std::move(bytes));
        entries.push_back({array.name + ".npy", files.back().span()});
    }
    write_zip_deflated(out, entries);
}

void write_npz_compressed(const fs::path& path, const std::vector<NpzArray>& arrays) {
    write_replacing(path, [&](std::ostream& out) { write_npz_compressed(out, arrays); });
}

void write_npz_compressed(const fs::path& path, const std::string& name, std::span<const std::size_t> shape, Scalar type,
                          const void* values) {
    write_npz_compressed(path, {{name, {shape.begin(), shape.end()}, type, values}});
}

}  // namespace mapbarber::io
