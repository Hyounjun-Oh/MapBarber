// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/memory/mapped_file.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>
#include <utility>

namespace mapbarber::memory {

namespace {
struct Descriptor {
    int fd = -1;
    ~Descriptor() {
        if (fd >= 0) ::close(fd);
    }
};
[[noreturn]] void fail(const char* what, const std::filesystem::path& path) {
    throw std::system_error(errno, std::generic_category(), std::string(what) + " " + path.string());
}
}  // namespace

MappedFile MappedFile::open(const std::filesystem::path& path) {
    Descriptor file{::open(path.c_str(), O_RDONLY | O_CLOEXEC)};
    if (file.fd < 0) fail("cannot open", path);
    struct stat info {};
    if (::fstat(file.fd, &info) != 0) fail("cannot read the size of", path);
    MappedFile out;
    if (info.st_size == 0) return out;  // mmap refuses empty files; an empty view is the right answer
    void* address = ::mmap(nullptr, static_cast<std::size_t>(info.st_size), PROT_READ, MAP_PRIVATE, file.fd, 0);
    if (address == MAP_FAILED) fail("cannot map", path);
    out.address_ = address;
    out.size_ = static_cast<std::size_t>(info.st_size);
    return out;  // the mapping stays valid after the descriptor is closed
}

MappedFile::~MappedFile() { unmap(); }

MappedFile::MappedFile(MappedFile&& other) noexcept
    : address_(std::exchange(other.address_, nullptr)), size_(std::exchange(other.size_, 0)) {}

MappedFile& MappedFile::operator=(MappedFile&& other) noexcept {
    if (this != &other) {
        unmap();
        address_ = std::exchange(other.address_, nullptr);
        size_ = std::exchange(other.size_, 0);
    }
    return *this;
}

void MappedFile::unmap() noexcept {
    if (address_ != nullptr) ::munmap(address_, size_);
    address_ = nullptr;
    size_ = 0;
}

void MappedFile::let_go() const noexcept {
    if (address_) ::madvise(address_, size_, MADV_DONTNEED);
}

void MappedFile::will_read_sequentially() const noexcept {
    if (address_ != nullptr) ::madvise(address_, size_, MADV_SEQUENTIAL);
}

}  // namespace mapbarber::memory
