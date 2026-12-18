// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Books bytes that a library or a std container holds (nanoflann's tree, a temporary vector) in the Ledger for as
// long as the booking lives, so the account stays complete even where memory is not a memory::Buffer.
#pragma once

#include <cstddef>
#include <utility>

#include "mapbarber/memory/ledger.hpp"

namespace mapbarber::memory {

class Booking {
public:
    Booking() noexcept = default;
    Booking(Category category, std::size_t bytes) : category_(category), bytes_(bytes) { Ledger::instance().acquire(category, bytes); }
    ~Booking() { Ledger::instance().release(category_, bytes_); }
    Booking(Booking&& other) noexcept : category_(other.category_), bytes_(std::exchange(other.bytes_, 0)) {}
    Booking& operator=(Booking&& other) noexcept {
        if (this != &other) {
            Ledger::instance().release(category_, bytes_);
            category_ = other.category_;
            bytes_ = std::exchange(other.bytes_, 0);
        }
        return *this;
    }
    Booking(const Booking&) = delete;
    Booking& operator=(const Booking&) = delete;
    std::size_t bytes() const noexcept { return bytes_; }

private:
    Category category_ = Category::Scratch;
    std::size_t bytes_ = 0;
};

}  // namespace mapbarber::memory
