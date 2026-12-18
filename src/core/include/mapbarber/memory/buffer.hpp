// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// An owning, fixed-size, 64-byte aligned array of trivially copyable values, booked in the Ledger.
//
// Move-only: copying a large array is always written out (clone()), so it shows in code review and profiles.
// The bytes are booked before they are allocated and given back when the buffer dies; a failed allocation or
// a budget refusal leaves the Ledger as it was.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

#include "mapbarber/memory/ledger.hpp"

namespace mapbarber::memory {

inline constexpr std::size_t kAlignment = 64;

template <class T>
    requires std::is_trivially_copyable_v<T>
class Buffer {
public:
    Buffer() noexcept = default;

    // Values left uninitialised: for buffers that are filled right away.
    static Buffer uninitialized(std::size_t size, Category category) { return Buffer(size, category); }

    static Buffer zeros(std::size_t size, Category category) {
        Buffer out(size, category);
        if (size) std::memset(static_cast<void*>(out.data_), 0, out.bytes());
        return out;
    }

    static Buffer filled(std::size_t size, Category category, const T& value) {
        Buffer out(size, category);
        std::fill_n(out.data_, size, value);
        return out;
    }

    ~Buffer() { free(); }

    Buffer(Buffer&& other) noexcept
        : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)), category_(other.category_) {}

    Buffer& operator=(Buffer&& other) noexcept {
        if (this != &other) {
            free();
            data_ = std::exchange(other.data_, nullptr);
            size_ = std::exchange(other.size_, 0);
            category_ = other.category_;
        }
        return *this;
    }

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    // An explicit copy, booked under `category` (the same as this buffer's by default).
    Buffer clone() const { return clone(category_); }
    Buffer clone(Category category) const {
        Buffer out(size_, category);
        if (size_) std::memcpy(static_cast<void*>(out.data_), data_, bytes());
        return out;
    }

    T* data() noexcept { return data_; }
    const T* data() const noexcept { return data_; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    std::size_t bytes() const noexcept { return size_ * sizeof(T); }
    Category category() const noexcept { return category_; }

    T& operator[](std::size_t i) noexcept { return data_[i]; }
    const T& operator[](std::size_t i) const noexcept { return data_[i]; }
    T* begin() noexcept { return data_; }
    T* end() noexcept { return data_ + size_; }
    const T* begin() const noexcept { return data_; }
    const T* end() const noexcept { return data_ + size_; }

    std::span<T> span() noexcept { return {data_, size_}; }
    std::span<const T> span() const noexcept { return {data_, size_}; }

private:
    Buffer(std::size_t size, Category category) : category_(category) {
        if (size == 0) return;
        if (size > static_cast<std::size_t>(-1) / sizeof(T)) throw std::bad_array_new_length();
        const std::size_t count = size * sizeof(T);
        Ledger::instance().acquire(category, count);
        void* memory = ::operator new(count, std::align_val_t{kAlignment}, std::nothrow);
        if (memory == nullptr) {
            Ledger::instance().release(category, count);
            throw std::bad_alloc();
        }
        data_ = static_cast<T*>(memory);
        size_ = size;
    }

    void free() noexcept {
        if (data_ == nullptr) return;
        Ledger::instance().release(category_, bytes());
        ::operator delete(static_cast<void*>(data_), std::align_val_t{kAlignment});
        data_ = nullptr;
        size_ = 0;
    }

    T* data_ = nullptr;
    std::size_t size_ = 0;
    Category category_ = Category::Scratch;
};

}  // namespace mapbarber::memory
