// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Process-wide account of the memory MapBarber's own buffers hold, by category, with an optional limit.
//
// Every owning buffer (memory::Buffer, memory::BitSet) registers its bytes here when it allocates and gives
// them back when it is destroyed, so the app can always say what holds memory and refuse work that would not
// fit instead of being killed by the OS. Memory-mapped files are not counted: the OS can drop their pages.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace mapbarber::memory {

enum class Category : std::uint8_t {
    Points,   // coordinates and per-point fields of loaded data
    Labels,   // classes, objects, per-point state bits
    Index,    // spatial indexes (k-d trees, voxel hashes)
    Undo,     // undo / redo journal
    Render,   // CPU-side copies kept for drawing
    Scratch,  // temporaries of one operation
    Count
};

std::string_view name(Category category) noexcept;

class BudgetExceeded : public std::runtime_error {
public:
    BudgetExceeded(Category category, std::size_t requested, std::size_t in_use, std::size_t limit);
    Category category() const noexcept { return category_; }
    std::size_t requested() const noexcept { return requested_; }

private:
    Category category_;
    std::size_t requested_;
};

class Ledger {
public:
    static Ledger& instance() noexcept;

    // Book `bytes` under `category`; throws BudgetExceeded (and books nothing) when the limit would be crossed.
    void acquire(Category category, std::size_t bytes);
    void release(Category category, std::size_t bytes) noexcept;

    std::size_t used(Category category) const noexcept;
    std::size_t total() const noexcept { return total_.load(std::memory_order_relaxed); }
    std::size_t peak() const noexcept { return peak_.load(std::memory_order_relaxed); }
    bool fits(std::size_t bytes) const noexcept;

    // 0 means no limit.
    void set_limit(std::size_t bytes) noexcept { limit_.store(bytes, std::memory_order_relaxed); }
    std::size_t limit() const noexcept { return limit_.load(std::memory_order_relaxed); }
    void reset_peak() noexcept { peak_.store(total(), std::memory_order_relaxed); }

    // One line per category with bytes in use, for logs and the status bar.
    std::string report() const;

private:
    Ledger() = default;
    std::array<std::atomic<std::size_t>, static_cast<std::size_t>(Category::Count)> used_{};
    std::atomic<std::size_t> total_{0};
    std::atomic<std::size_t> peak_{0};
    std::atomic<std::size_t> limit_{0};
};

}  // namespace mapbarber::memory
