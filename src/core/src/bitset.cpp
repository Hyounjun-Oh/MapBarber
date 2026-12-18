// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/memory/bitset.hpp"

namespace mapbarber::memory {

BitSet::BitSet(std::size_t size, Category category, bool value)
    : words_(Buffer<std::uint64_t>::filled((size + 63) / 64, category, value ? ~std::uint64_t{0} : 0)), size_(size) {
    clear_tail();
}

void BitSet::clear_tail() noexcept {
    if (size_ % 64 && !words_.empty()) words_[words_.size() - 1] &= (std::uint64_t{1} << (size_ % 64)) - 1;
}

void BitSet::fill(std::size_t first, std::size_t last, bool value) noexcept {
    if (last > size_) last = size_;
    while (first < last && (first & 63)) assign(first++, value);
    while (first + 64 <= last) {
        words_[first >> 6] = value ? ~std::uint64_t{0} : 0;
        first += 64;
    }
    while (first < last) assign(first++, value);
}

std::size_t BitSet::count() const noexcept {
    std::size_t total = 0;
    for (const std::uint64_t word : words_) total += static_cast<std::size_t>(std::popcount(word));
    return total;
}

bool BitSet::any() const noexcept {
    for (const std::uint64_t word : words_)
        if (word) return true;
    return false;
}

BitSet BitSet::clone() const {
    BitSet out;
    out.words_ = words_.clone();
    out.size_ = size_;
    return out;
}

}  // namespace mapbarber::memory
