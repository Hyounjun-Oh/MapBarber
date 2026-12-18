// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/memory/ledger.hpp"

#include <cstdio>

namespace mapbarber::memory {

std::string_view name(Category category) noexcept {
    switch (category) {
        case Category::Points: return "points";
        case Category::Labels: return "labels";
        case Category::Index: return "index";
        case Category::Undo: return "undo";
        case Category::Render: return "render";
        case Category::Scratch: return "scratch";
        case Category::Count: break;
    }
    return "?";
}

namespace {
std::string describe(Category category, std::size_t requested, std::size_t in_use, std::size_t limit) {
    char text[200];
    std::snprintf(text, sizeof text, "memory limit: %zu MiB more for %.*s would exceed %zu MiB (%zu MiB in use)",
                  requested >> 20, static_cast<int>(name(category).size()), name(category).data(), limit >> 20,
                  in_use >> 20);
    return text;
}
}  // namespace

BudgetExceeded::BudgetExceeded(Category category, std::size_t requested, std::size_t in_use, std::size_t limit)
    : std::runtime_error(describe(category, requested, in_use, limit)), category_(category), requested_(requested) {}

Ledger& Ledger::instance() noexcept {
    static Ledger ledger;
    return ledger;
}

void Ledger::acquire(Category category, std::size_t bytes) {
    if (bytes == 0) return;
    std::size_t current = total_.load(std::memory_order_relaxed);
    for (;;) {
        const std::size_t limit = limit_.load(std::memory_order_relaxed);
        if (limit != 0 && (bytes > limit || current > limit - bytes)) {
            throw BudgetExceeded(category, bytes, current, limit);
        }
        if (total_.compare_exchange_weak(current, current + bytes, std::memory_order_relaxed)) break;
    }
    used_[static_cast<std::size_t>(category)].fetch_add(bytes, std::memory_order_relaxed);
    const std::size_t now = current + bytes;
    std::size_t peak = peak_.load(std::memory_order_relaxed);
    while (now > peak && !peak_.compare_exchange_weak(peak, now, std::memory_order_relaxed)) {
    }
}

void Ledger::release(Category category, std::size_t bytes) noexcept {
    if (bytes == 0) return;
    used_[static_cast<std::size_t>(category)].fetch_sub(bytes, std::memory_order_relaxed);
    total_.fetch_sub(bytes, std::memory_order_relaxed);
}

std::size_t Ledger::used(Category category) const noexcept {
    return used_[static_cast<std::size_t>(category)].load(std::memory_order_relaxed);
}

bool Ledger::fits(std::size_t bytes) const noexcept {
    const std::size_t limit = limit_.load(std::memory_order_relaxed);
    const std::size_t current = total();
    return limit == 0 || (bytes <= limit && current <= limit - bytes);
}

std::string Ledger::report() const {
    std::string out;
    char line[96];
    for (std::size_t i = 0; i < static_cast<std::size_t>(Category::Count); ++i) {
        const auto category = static_cast<Category>(i);
        std::snprintf(line, sizeof line, "%-8.*s %10.1f MiB\n", static_cast<int>(name(category).size()),
                      name(category).data(), static_cast<double>(used(category)) / (1 << 20));
        out += line;
    }
    std::snprintf(line, sizeof line, "%-8s %10.1f MiB (peak %.1f MiB)\n", "total",
                  static_cast<double>(total()) / (1 << 20), static_cast<double>(peak()) / (1 << 20));
    out += line;
    return out;
}

}  // namespace mapbarber::memory
