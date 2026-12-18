// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/image.hpp"

#include <zlib.h>

#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

#ifdef MAPBARBER_JPEG
#include <csetjmp>
#include <cstdio>
#include <jpeglib.h>
#endif

namespace mapbarber::io {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kLargest = 16384;

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::string out((std::istreambuf_iterator<char>(in)), {});
    return out;
}

std::uint32_t big(const std::string& s, std::size_t at) {
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at])) << 24) | (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 1])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 2])) << 8) | static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 3]));
}

int paeth(int a, int b, int c) {
    const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

Image read_png(const std::string& file) {
    if (file.size() < 8 || file.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) != 0) throw std::runtime_error("not a PNG file");
    std::size_t width = 0, height = 0;
    int depth = 0, type = -1;
    std::string packed;
    for (std::size_t at = 8; at + 12 <= file.size();) {
        const std::size_t size = big(file, at);
        if (size > file.size() - at - 12) throw std::runtime_error("a PNG file that is cut short");
        const std::string kind = file.substr(at + 4, 4);
        if (kind == "IHDR" && size >= 13) {
            width = big(file, at + 8), height = big(file, at + 12);
            depth = static_cast<unsigned char>(file[at + 16]), type = static_cast<unsigned char>(file[at + 17]);
            if (file[at + 18] != 0 || file[at + 19] != 0 || file[at + 20] != 0) throw std::runtime_error("PNG files with interlacing are not read");
        } else if (kind == "IDAT") {
            packed.append(file, at + 8, size);
        } else if (kind == "IEND") {
            break;
        }
        at += 12 + size;
    }
    const int channels = type == 0 ? 1 : type == 2 ? 3 : type == 6 ? 4 : type == 4 ? 2 : 0;
    if (!channels || (depth != 8 && depth != 16)) throw std::runtime_error("PNG files of this kind are not read (8-bit grey, RGB, RGBA or 16-bit grey are)");
    if (!width || !height || width > kLargest || height > kLargest) throw std::runtime_error("a PNG picture of an unusable size");
    const std::size_t pixel = static_cast<std::size_t>(channels) * static_cast<std::size_t>(depth / 8), row = width * pixel;
    std::vector<std::uint8_t> raw(height * (row + 1));
    uLongf got = static_cast<uLongf>(raw.size());
    if (::uncompress(raw.data(), &got, reinterpret_cast<const Bytef*>(packed.data()), static_cast<uLong>(packed.size())) != Z_OK || got != raw.size())
        throw std::runtime_error("a PNG file whose picture cannot be unpacked");
    std::vector<std::uint8_t> rows(height * row);
    for (std::size_t y = 0; y < height; ++y) {
        const std::uint8_t filter = raw[y * (row + 1)];
        const std::uint8_t* in = raw.data() + y * (row + 1) + 1;
        std::uint8_t* out = rows.data() + y * row;
        const std::uint8_t* up = y ? out - row : nullptr;
        for (std::size_t k = 0; k < row; ++k) {
            const int a = k >= pixel ? out[k - pixel] : 0, b = up ? up[k] : 0, c = up && k >= pixel ? up[k - pixel] : 0;
            int v = in[k];
            switch (filter) {
                case 0: break;
                case 1: v += a; break;
                case 2: v += b; break;
                case 3: v += (a + b) / 2; break;
                case 4: v += paeth(a, b, c); break;
                default: throw std::runtime_error("a PNG file with an unknown filter");
            }
            out[k] = static_cast<std::uint8_t>(v & 0xFF);
        }
    }
    Image image;
    image.width = width, image.height = height;
    const std::size_t count = width * height;
    if (channels == 1 && depth == 16) {
        image.depth.resize(count);
        for (std::size_t k = 0; k < count; ++k) image.depth[k] = static_cast<std::uint16_t>((rows[2 * k] << 8) | rows[2 * k + 1]);
        return image;
    }
    image.rgb.resize(3 * count);
    const std::size_t step = static_cast<std::size_t>(depth / 8);
    for (std::size_t k = 0; k < count; ++k)
        for (std::size_t c = 0; c < 3; ++c) {
            const std::size_t from = channels >= 3 ? c : 0;  // grey: the same in all three
            image.rgb[3 * k + c] = rows[(k * static_cast<std::size_t>(channels) + from) * step];
        }
    return image;
}

#ifdef MAPBARBER_JPEG
struct Failure {
    jpeg_error_mgr manager;
    std::jmp_buf back;
};
void failed(j_common_ptr info) { std::longjmp(reinterpret_cast<Failure*>(info->err)->back, 1); }

// Plain data only between setjmp and longjmp: what libjpeg needs is set up outside, the rows are written into `out`.
bool decode_jpeg(const std::string& file, std::size_t& width, std::size_t& height, std::vector<std::uint8_t>& out) {
    jpeg_decompress_struct info{};
    Failure failure{};
    info.err = jpeg_std_error(&failure.manager);
    failure.manager.error_exit = failed;
    if (setjmp(failure.back)) {
        jpeg_destroy_decompress(&info);
        return false;
    }
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, reinterpret_cast<const unsigned char*>(file.data()), static_cast<unsigned long>(file.size()));
    jpeg_read_header(&info, TRUE);
    info.out_color_space = JCS_RGB;
    jpeg_start_decompress(&info);
    width = info.output_width, height = info.output_height;
    if (!width || !height || width > kLargest || height > kLargest || info.output_components != 3) {
        jpeg_destroy_decompress(&info);
        return false;
    }
    out.resize(3 * width * height);
    while (info.output_scanline < info.output_height) {
        unsigned char* row = out.data() + 3 * width * info.output_scanline;
        jpeg_read_scanlines(&info, &row, 1);
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);
    return true;
}
#endif

void chunk(std::string& out, const char* kind, const std::string& data) {
    const auto put = [&](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((value >> shift) & 0xFF);
    };
    put(static_cast<std::uint32_t>(data.size()));
    const std::string body = std::string(kind, 4) + data;
    out += body;
    put(static_cast<std::uint32_t>(::crc32(0, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))));
}

std::string png_of(std::size_t width, std::size_t height, int depth, int type, const std::string& raw) {
    uLongf size = ::compressBound(static_cast<uLong>(raw.size()));
    std::string packed(size, '\0');
    if (::compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), static_cast<uLong>(raw.size()), 6) != Z_OK)
        throw std::runtime_error("the picture could not be packed");
    packed.resize(size);
    std::string out("\x89PNG\r\n\x1a\n", 8), header;
    for (const std::size_t value : {width, height})
        for (int shift = 24; shift >= 0; shift -= 8) header += static_cast<char>((value >> shift) & 0xFF);
    header += static_cast<char>(depth), header += static_cast<char>(type), header += std::string(3, '\0');
    chunk(out, "IHDR", header), chunk(out, "IDAT", packed), chunk(out, "IEND", "");
    return out;
}

}  // namespace

bool jpeg_supported() noexcept {
#ifdef MAPBARBER_JPEG
    return true;
#else
    return false;
#endif
}

Image read_image(const fs::path& path) {
    const std::string file = bytes_of(path);
    if (file.size() >= 8 && file.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0) return read_png(file);
    if (file.size() >= 3 && static_cast<unsigned char>(file[0]) == 0xFF && static_cast<unsigned char>(file[1]) == 0xD8) {
#ifdef MAPBARBER_JPEG
        Image image;
        if (!decode_jpeg(file, image.width, image.height, image.rgb)) throw std::runtime_error("a JPEG file that cannot be read");
        return image;
#else
        throw std::runtime_error("JPEG pictures need libjpeg, which this build of the program does not have");
#endif
    }
    throw std::runtime_error("neither a PNG nor a JPEG picture");
}

std::string png_file(std::size_t width, std::size_t height, const std::vector<std::uint8_t>& rgb) {
    std::string raw;
    raw.reserve(height * (3 * width + 1));
    for (std::size_t y = 0; y < height; ++y) {
        raw += '\0';
        raw.append(reinterpret_cast<const char*>(rgb.data()) + 3 * y * width, 3 * width);
    }
    return png_of(width, height, 8, 2, raw);
}

std::string png_file_depth(std::size_t width, std::size_t height, const std::vector<std::uint16_t>& depth) {
    std::string raw;
    raw.reserve(height * (2 * width + 1));
    for (std::size_t y = 0; y < height; ++y) {
        raw += '\0';
        for (std::size_t x = 0; x < width; ++x) raw += static_cast<char>(depth[y * width + x] >> 8), raw += static_cast<char>(depth[y * width + x] & 0xFF);
    }
    return png_of(width, height, 16, 0, raw);
}

}  // namespace mapbarber::io
