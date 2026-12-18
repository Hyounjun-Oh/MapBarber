// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// A read-only memory map of a whole file (RAII). Frames on disk are read through these views without
// copying: the OS pages them in on use and may drop them under pressure, so they are not booked in the Ledger.
#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

namespace mapbarber::memory {

class MappedFile {
public:
    MappedFile() noexcept = default;
    // Throws std::system_error when the file cannot be opened or mapped.
    static MappedFile open(const std::filesystem::path& path);

    ~MappedFile();
    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&& other) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    std::span<const std::byte> bytes() const noexcept { return {static_cast<const std::byte*>(address_), size_}; }
    std::size_t size() const noexcept { return size_; }

    // Tell the OS the whole file will be read front to back (bigger read-ahead).
    void will_read_sequentially() const noexcept;
    // Give the pages back to the OS after one pass (it still has them cached); they are mapped in again when read.
    void let_go() const noexcept;

private:
    void unmap() noexcept;
    void* address_ = nullptr;
    std::size_t size_ = 0;
};

}  // namespace mapbarber::memory
