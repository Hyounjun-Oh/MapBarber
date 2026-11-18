// Label files: SemanticKITTI .label (class in the low 16 bits, object in the high 16), .npy and text columns
// (formats.read_label_file / write_label_file). MapBarber's .labels.npz sidecars are not ported yet.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include "mapbarber/io/record_table.hpp"

namespace mapbarber::io {

// Throws std::runtime_error when the file holds another number of labels than `count` (when given).
Labels read_label_file(const std::filesystem::path& path, std::optional<std::size_t> count = std::nullopt);

// A .label file; `inst` may be empty (object 0). Replaced only when writing succeeded.
void write_label_file(const std::filesystem::path& path, std::span<const std::uint16_t> cls,
                      std::span<const std::uint32_t> inst = {});

}  // namespace mapbarber::io
