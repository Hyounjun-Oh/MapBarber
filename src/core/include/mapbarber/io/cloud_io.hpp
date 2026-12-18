// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Point files: PCD (ascii, binary), PLY (ascii, binary either endianness), text (.xyz .txt .csv), raw LiDAR
// .bin scans, .npy arrays and LAS/LAZ (las.hpp) — read into a RecordTable and written back like the Python version's
// formats.py. .npz point archives are read by their centers / points / xyz array.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "mapbarber/io/record_table.hpp"

namespace mapbarber::io {

enum class Format { Unknown, Bt, Ot, Pcd, Ply, Xyz, Npy, Npz, Yaml, Pgm, Png, Bmp, Bin, Las, Frames };

std::string_view format_name(Format format) noexcept;
Format format_of_extension(const std::filesystem::path& path) noexcept;
// From the extension, else the file's first bytes; a folder (or `folder::part`) is a set of frames.
Format detect(const std::filesystem::path& path);

// Throws std::runtime_error (bad or unsupported file) or std::system_error (cannot read).
RecordTable read_cloud(const std::filesystem::path& path);

// Writes every field the format can hold; the file is replaced only when writing succeeded.
// `format` Unknown means: from the target's extension.
void save_cloud(const std::filesystem::path& path, const RecordTable& table, Format format = Format::Unknown);

// Field names split into (those the format stores, those it cannot) — what the save dialog warns about.
std::pair<std::vector<std::string>, std::vector<std::string>> cloud_fields(const RecordTable& table, Format format);

}  // namespace mapbarber::io
