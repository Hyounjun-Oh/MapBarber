// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Pictures, as far as the photos taken with a scan need them: PNG read and written by the program itself (8-bit grey,
// RGB, RGBA and 16-bit grey, as depth images are), and JPEG read through libjpeg when the program was built with it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mapbarber::io {

struct Image {
    std::size_t width = 0, height = 0;
    std::vector<std::uint8_t> rgb;     // 3 bytes a pixel, rows from the top; empty for a depth image
    std::vector<std::uint16_t> depth;  // one value a pixel, as the 16-bit grey PNG holds it; empty for a colour image
};

// A colour picture (PNG or JPEG, by its first bytes) as RGB, or a 16-bit grey PNG as depth values. Throws
// std::runtime_error for anything else, and for pictures larger than 16384 pixels either way.
Image read_image(const std::filesystem::path& path);
bool jpeg_supported() noexcept;

// RGB rows as the bytes of a PNG file.
std::string png_file(std::size_t width, std::size_t height, const std::vector<std::uint8_t>& rgb);
// A 16-bit grey PNG (for tests and tools).
std::string png_file_depth(std::size_t width, std::size_t height, const std::vector<std::uint16_t>& depth);

}  // namespace mapbarber::io
