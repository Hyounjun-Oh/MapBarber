// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "laz.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#ifdef MAPBARBER_LASZIP
#include <laszip/laszip_api.h>
#endif

namespace mapbarber::io::laz {

#ifndef MAPBARBER_LASZIP

bool available() noexcept { return false; }

[[noreturn]] void missing() {
    throw std::runtime_error("LAZ files need the LASzip library, which this build of MapBarber was made without (Ubuntu: liblaszip-dev)");
}
void read(const std::filesystem::path&, int, std::size_t, std::uint64_t, const std::function<void(const std::byte*)>&) { missing(); }
void write(std::ostream&, std::span<const std::byte>, const std::vector<Vlr>&, std::uint64_t, const std::function<void(std::byte*)>&) { missing(); }

#else

bool available() noexcept { return true; }

namespace {

class Handle {
public:
    Handle() {
        if (laszip_create(&pointer_) != 0 || pointer_ == nullptr) throw std::runtime_error("LASzip could not start");
    }
    ~Handle() { laszip_destroy(pointer_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    laszip_POINTER get() const noexcept { return pointer_; }
    void check(laszip_I32 result, const char* what) const {
        if (result == 0) return;
        laszip_CHAR* error = nullptr;
        laszip_get_error(pointer_, &error);
        throw std::runtime_error(std::string("LAZ: ") + what + ": " + (error ? error : "unknown error"));
    }

private:
    laszip_POINTER pointer_ = nullptr;
};

template <class T>
void put(std::byte* record, std::size_t at, T value) {
    std::memcpy(record + at, &value, sizeof value);
}
template <class T>
T take(const std::byte* record, std::size_t at) {
    T value;
    std::memcpy(&value, record + at, sizeof value);
    return value;
}

std::size_t standard_size(int format) {
    static constexpr std::size_t sizes[] = {20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
    if (format < 0 || format > 10) throw std::runtime_error("LAS point format " + std::to_string(format) + " does not exist");
    return sizes[format];
}
// Where a part of the record starts; 0 when the point format has no such part (byte 0 is always X).
std::size_t gps_at(int f) { return f >= 6 ? 22 : (f == 1 || f >= 3) ? 20 : 0; }
std::size_t rgb_at(int f) { return f == 2 ? 20 : (f == 3 || f == 5) ? 28 : (f == 7 || f == 8 || f == 10) ? 30 : 0; }
std::size_t nir_at(int f) { return f == 8 || f == 10 ? 36 : 0; }
std::size_t wave_at(int f) { return f == 4 ? 28 : f == 5 ? 34 : f == 9 ? 30 : f == 10 ? 38 : 0; }

void to_record(const laszip_point& p, int f, std::size_t length, std::byte* r) {
    std::memset(r, 0, length);
    put(r, 0, p.X), put(r, 4, p.Y), put(r, 8, p.Z), put(r, 12, p.intensity);
    if (f < 6) {
        put(r, 14, static_cast<std::uint8_t>((p.return_number & 7) | (p.number_of_returns & 7) << 3 | (p.scan_direction_flag & 1) << 6 | (p.edge_of_flight_line & 1) << 7));
        put(r, 15, static_cast<std::uint8_t>((p.classification & 31) | (p.synthetic_flag & 1) << 5 | (p.keypoint_flag & 1) << 6 | (p.withheld_flag & 1) << 7));
        put(r, 16, p.scan_angle_rank), put(r, 17, p.user_data), put(r, 18, p.point_source_ID);
    } else {
        put(r, 14, static_cast<std::uint8_t>((p.extended_return_number & 15) | (p.extended_number_of_returns & 15) << 4));
        put(r, 15, static_cast<std::uint8_t>((p.extended_classification_flags & 15) | (p.extended_scanner_channel & 3) << 4 | (p.scan_direction_flag & 1) << 6 |
                                             (p.edge_of_flight_line & 1) << 7));
        put(r, 16, p.extended_classification), put(r, 17, p.user_data), put(r, 18, p.extended_scan_angle), put(r, 20, p.point_source_ID);
    }
    if (const auto at = gps_at(f)) put(r, at, p.gps_time);
    if (const auto at = rgb_at(f))
        for (std::size_t c = 0; c < 3; ++c) put(r, at + 2 * c, p.rgb[c]);
    if (const auto at = nir_at(f)) put(r, at, p.rgb[3]);
    if (const auto at = wave_at(f)) std::memcpy(r + at, p.wave_packet, 29);
    const std::size_t extra = length - standard_size(f);
    if (extra && p.extra_bytes && p.num_extra_bytes > 0) std::memcpy(r + standard_size(f), p.extra_bytes, std::min<std::size_t>(extra, static_cast<std::size_t>(p.num_extra_bytes)));
}

// LASzip's point is made of bit fields; every value put into one is masked to its width first.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
void from_record(const std::byte* r, int f, std::size_t length, laszip_point& p) {
    p.X = take<std::int32_t>(r, 0), p.Y = take<std::int32_t>(r, 4), p.Z = take<std::int32_t>(r, 8);
    p.intensity = take<std::uint16_t>(r, 12);
    const auto b14 = take<std::uint8_t>(r, 14), b15 = take<std::uint8_t>(r, 15);
    if (f < 6) {
        p.return_number = b14 & 7, p.number_of_returns = (b14 >> 3) & 7, p.scan_direction_flag = (b14 >> 6) & 1, p.edge_of_flight_line = (b14 >> 7) & 1;
        p.classification = b15 & 31, p.synthetic_flag = (b15 >> 5) & 1, p.keypoint_flag = (b15 >> 6) & 1, p.withheld_flag = (b15 >> 7) & 1;
        p.scan_angle_rank = take<std::int8_t>(r, 16), p.user_data = take<std::uint8_t>(r, 17), p.point_source_ID = take<std::uint16_t>(r, 18);
    } else {
        p.extended_point_type = 1;
        p.extended_return_number = b14 & 15, p.extended_number_of_returns = (b14 >> 4) & 15;
        p.return_number = std::min(b14 & 15, 7), p.number_of_returns = std::min((b14 >> 4) & 15, 7);
        p.extended_classification_flags = b15 & 15, p.extended_scanner_channel = (b15 >> 4) & 3;
        p.synthetic_flag = b15 & 1, p.keypoint_flag = (b15 >> 1) & 1, p.withheld_flag = (b15 >> 2) & 1;  // LASzip wants both the same
        p.scan_direction_flag = (b15 >> 6) & 1, p.edge_of_flight_line = (b15 >> 7) & 1;
        p.extended_classification = take<std::uint8_t>(r, 16);
        p.classification = p.extended_classification < 32 ? p.extended_classification : 0;  // zero or the same, as LASzip asks
        p.user_data = take<std::uint8_t>(r, 17), p.extended_scan_angle = take<std::int16_t>(r, 18), p.point_source_ID = take<std::uint16_t>(r, 20);
        p.scan_angle_rank = static_cast<std::int8_t>(std::clamp(p.extended_scan_angle * 0.006, -90.0, 90.0));
    }
    if (const auto at = gps_at(f)) p.gps_time = take<double>(r, at);
    if (const auto at = rgb_at(f))
        for (std::size_t c = 0; c < 3; ++c) p.rgb[c] = take<std::uint16_t>(r, at + 2 * c);
    if (const auto at = nir_at(f)) p.rgb[3] = take<std::uint16_t>(r, at);
    if (const auto at = wave_at(f)) std::memcpy(p.wave_packet, r + at, 29);
    const std::size_t extra = length - standard_size(f);
    if (extra) {
        if (!p.extra_bytes || p.num_extra_bytes < static_cast<laszip_I32>(extra)) throw std::runtime_error("LAZ: LASzip did not make room for the extra bytes");
        std::memcpy(p.extra_bytes, r + standard_size(f), extra);
    }
}
#pragma GCC diagnostic pop

}  // namespace

void read(const std::filesystem::path& path, int format, std::size_t record_length, std::uint64_t count,
          const std::function<void(const std::byte*)>& each) {
    Handle zip;
    laszip_BOOL compressed = 0;
    zip.check(laszip_open_reader(zip.get(), path.c_str(), &compressed), "cannot open the file");
    laszip_point* point = nullptr;
    zip.check(laszip_get_point_pointer(zip.get(), &point), "no point");
    std::vector<std::byte> record(record_length);
    for (std::uint64_t i = 0; i < count; ++i) {
        zip.check(laszip_read_point(zip.get()), "the points end early or are damaged");
        to_record(*point, format, record_length, record.data());
        each(record.data());
    }
    zip.check(laszip_close_reader(zip.get()), "cannot close the file");
}

void write(std::ostream& out, std::span<const std::byte> h, const std::vector<Vlr>& vlrs, std::uint64_t count,
           const std::function<void(std::byte*)>& next) {
    Handle zip;
    laszip_header* header = nullptr;
    zip.check(laszip_get_header_pointer(zip.get(), &header), "no header");
    const auto* b = h.data();
    header->file_source_ID = take<std::uint16_t>(b, 4);
    header->global_encoding = take<std::uint16_t>(b, 6);
    header->version_major = take<std::uint8_t>(b, 24), header->version_minor = take<std::uint8_t>(b, 25);
    std::memcpy(header->system_identifier, b + 26, 32);
    std::memcpy(header->generating_software, b + 58, 32);
    header->file_creation_day = take<std::uint16_t>(b, 90), header->file_creation_year = take<std::uint16_t>(b, 92);
    header->header_size = take<std::uint16_t>(b, 94);
    header->offset_to_point_data = header->header_size;  // the VLRs added below move it
    header->number_of_variable_length_records = 0;
    header->point_data_format = take<std::uint8_t>(b, 104);
    header->point_data_record_length = take<std::uint16_t>(b, 105);
    header->number_of_point_records = take<std::uint32_t>(b, 107);
    for (int k = 0; k < 5; ++k) header->number_of_points_by_return[k] = take<std::uint32_t>(b, 111 + 4 * static_cast<std::size_t>(k));
    header->x_scale_factor = take<double>(b, 131), header->y_scale_factor = take<double>(b, 139), header->z_scale_factor = take<double>(b, 147);
    header->x_offset = take<double>(b, 155), header->y_offset = take<double>(b, 163), header->z_offset = take<double>(b, 171);
    header->max_x = take<double>(b, 179), header->min_x = take<double>(b, 187);
    header->max_y = take<double>(b, 195), header->min_y = take<double>(b, 203);
    header->max_z = take<double>(b, 211), header->min_z = take<double>(b, 219);
    if (header->version_minor >= 4) {
        header->extended_number_of_point_records = take<std::uint64_t>(b, 247);
        for (std::size_t k = 0; k < 15; ++k) header->extended_number_of_points_by_return[k] = take<std::uint64_t>(b, 255 + 8 * k);
    }
    for (const auto& vlr : vlrs) {
        char user[16] = {}, description[32] = {};
        std::memcpy(user, vlr.user.data(), std::min<std::size_t>(vlr.user.size(), 16));
        std::memcpy(description, vlr.description.data(), std::min<std::size_t>(vlr.description.size(), 32));
        zip.check(laszip_add_vlr(zip.get(), user, vlr.record, static_cast<laszip_U16>(vlr.data.size()), description,
                                 reinterpret_cast<const laszip_U8*>(vlr.data.data())),
                  "cannot add a VLR");
    }
    zip.check(laszip_preserve_generating_software(zip.get(), 1), "cannot keep the program's name");
    zip.check(laszip_open_writer_stream(zip.get(), out, 1, 0), "cannot start writing");
    laszip_point* point = nullptr;
    zip.check(laszip_get_point_pointer(zip.get(), &point), "no point");
    const int format = header->point_data_format;
    const std::size_t length = header->point_data_record_length;
    std::vector<std::byte> record(length);
    for (std::uint64_t i = 0; i < count; ++i) {
        next(record.data());
        from_record(record.data(), format, length, *point);
        zip.check(laszip_write_point(zip.get()), "cannot write a point");
    }
    zip.check(laszip_close_writer(zip.get()), "cannot finish the file");
}

#endif

}  // namespace mapbarber::io::laz
