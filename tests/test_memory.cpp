// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <filesystem>

#include "mapbarber/io/kitti_scan.hpp"
#include "mapbarber/memory/bitset.hpp"
#include "mapbarber/memory/buffer.hpp"
#include "mapbarber/memory/ledger.hpp"
#include "mapbarber/memory/mapped_file.hpp"

using namespace mapbarber;
using memory::Buffer;
using memory::Category;
using memory::Ledger;

namespace {
struct LimitGuard {
    explicit LimitGuard(std::size_t bytes) { Ledger::instance().set_limit(bytes); }
    ~LimitGuard() { Ledger::instance().set_limit(0); }
};
std::filesystem::path temp_file(const char* name, const void* data, std::size_t size) {
    auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path, std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return path;
}
}  // namespace

TEST_CASE("buffers book their bytes and give them back") {
    auto& ledger = Ledger::instance();
    const auto before = ledger.used(Category::Points);
    {
        auto points = Buffer<float>::zeros(1000, Category::Points);
        CHECK(ledger.used(Category::Points) == before + 4000);
        CHECK(reinterpret_cast<std::uintptr_t>(points.data()) % memory::kAlignment == 0);
        CHECK(points[999] == 0.0f);
        auto moved = std::move(points);
        CHECK(points.empty());
        CHECK(ledger.used(Category::Points) == before + 4000);  // a move books nothing
        auto copy = moved.clone(Category::Scratch);
        CHECK(ledger.used(Category::Scratch) >= 4000);
    }
    CHECK(ledger.used(Category::Points) == before);
}

TEST_CASE("the limit refuses an allocation and books nothing") {
    auto& ledger = Ledger::instance();
    const auto before = ledger.total();
    LimitGuard limit(before + 1024);
    CHECK(ledger.fits(1000));
    CHECK_FALSE(ledger.fits(4096));
    CHECK_THROWS_AS(Buffer<double>::zeros(1024, Category::Index), memory::BudgetExceeded);
    CHECK(ledger.total() == before);
    auto small = Buffer<std::uint8_t>::zeros(512, Category::Scratch);
    CHECK(ledger.total() == before + 512);
}

TEST_CASE("bit sets") {
    memory::BitSet bits(130, Category::Labels);
    CHECK(bits.bytes() == 3 * 8);
    CHECK_FALSE(bits.any());
    bits.fill(3, 70, true);
    bits.set(129);
    CHECK(bits.count() == 68);
    CHECK(bits.test(3));
    CHECK(bits.test(69));
    CHECK_FALSE(bits.test(70));
    std::size_t first = 0, seen = 0;
    bits.for_each([&](std::size_t i) { if (seen++ == 0) first = i; });
    CHECK(first == 3);
    CHECK(seen == 68);
    memory::BitSet all(70, Category::Labels, true);
    CHECK(all.count() == 70);  // bits past the end stay clear
}

TEST_CASE("KITTI scans are viewed in place") {
    const io::KittiPoint points[3] = {{1, 2, 3, 0.5f}, {4, 5, 6, 0.25f}, {-1, -2, -3, 1}};
    const auto path = temp_file("mapbarber_scan.bin", points, sizeof points);
    const auto before = Ledger::instance().total();
    const auto scan = io::KittiScan::open(path);
    REQUIRE(scan.size() == 3);
    CHECK(scan.points()[1].y == 5.0f);
    CHECK(scan.points()[2].intensity == 1.0f);
    CHECK(Ledger::instance().total() == before);  // mapped, not copied
    const char odd[10] = {};
    const auto broken = temp_file("mapbarber_broken.bin", odd, sizeof odd);
    CHECK_THROWS_AS(io::KittiScan::open(broken), std::runtime_error);
    const auto empty = temp_file("mapbarber_empty.bin", odd, 0);
    CHECK(io::KittiScan::open(empty).size() == 0);
    CHECK_THROWS_AS(memory::MappedFile::open("/nonexistent/scan.bin"), std::system_error);
    std::filesystem::remove(path);
    std::filesystem::remove(broken);
    std::filesystem::remove(empty);
}
