// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// One bit per point (alive, selected, pending, …): 1/8 of the bool arrays the Python version keeps.
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "mapbarber/memory/buffer.hpp"

namespace mapbarber::memory {

class BitSet {
public:
    BitSet() = default;
    BitSet(std::size_t size, Category category, bool value = false);

    std::size_t size() const noexcept { return size_; }
    std::size_t bytes() const noexcept { return words_.bytes(); }

    bool test(std::size_t i) const noexcept { return (words_[i >> 6] >> (i & 63)) & 1u; }
    void set(std::size_t i) noexcept { words_[i >> 6] |= std::uint64_t{1} << (i & 63); }
    void reset(std::size_t i) noexcept { words_[i >> 6] &= ~(std::uint64_t{1} << (i & 63)); }
    void assign(std::size_t i, bool value) noexcept { value ? set(i) : reset(i); }

    // Set or clear [first, last).
    void fill(std::size_t first, std::size_t last, bool value) noexcept;
    void fill(bool value) noexcept { fill(0, size_, value); }

    std::size_t count() const noexcept;
    bool any() const noexcept;

    // Call f(i) for every set bit, in increasing order.
    template <class F>
    void for_each(F&& f) const {
        for (std::size_t w = 0; w < words_.size(); ++w) {
            std::uint64_t word = words_[w];
            while (word) {
                f((w << 6) + static_cast<std::size_t>(std::countr_zero(word)));
                word &= word - 1;
            }
        }
    }

    BitSet clone() const;

private:
    void clear_tail() noexcept;
    Buffer<std::uint64_t> words_;
    std::size_t size_ = 0;
};

}  // namespace mapbarber::memory
