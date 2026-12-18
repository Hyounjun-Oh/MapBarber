// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// A set of voxels in cubic chunks of 64 cells, and the class of each voxel, both kept in bricks of 8 x 8 x 8 cells:
// adding, removing and asking cost the same in a map of a thousand voxels and of ten million, and an edit touches
// the chunks it lies in only. A brick of cells takes 64 bytes, so the surfaces of a typical map cost 1 to 2 bytes a
// voxel (the Python version's chunk arrays: 4). Keys are those of algo/voxels.hpp.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "mapbarber/memory/booking.hpp"

namespace mapbarber::maps {

inline constexpr int kChunk = 64;
using Cell = std::array<std::int32_t, 3>;  // may be negative; the cell's lower corner is cell * resolution

inline Cell cell_of(std::int64_t key) noexcept {
    return {static_cast<std::int32_t>((key >> 32) & 0xFFFF) - 32768, static_cast<std::int32_t>((key >> 16) & 0xFFFF) - 32768, static_cast<std::int32_t>(key & 0xFFFF) - 32768};
}
inline bool in_range(const Cell& c) noexcept { return c[0] >= -32768 && c[0] < 32768 && c[1] >= -32768 && c[1] < 32768 && c[2] >= -32768 && c[2] < 32768; }
inline std::int64_t key_of(const Cell& c) noexcept {
    return (static_cast<std::int64_t>(c[0] + 32768) << 32) | (static_cast<std::int64_t>(c[1] + 32768) << 16) | static_cast<std::int64_t>(c[2] + 32768);
}

using ChunkId = std::uint32_t;  // ten bits an axis
inline ChunkId chunk_of(std::int64_t key) noexcept {
    const auto k = static_cast<std::uint64_t>(key);
    return static_cast<ChunkId>((((k >> 38) & 0x3FF) << 20) | (((k >> 22) & 0x3FF) << 10) | ((k >> 6) & 0x3FF));
}
inline Cell chunk_corner(ChunkId id) noexcept {
    return {static_cast<std::int32_t>(id >> 20) * kChunk - 32768, static_cast<std::int32_t>((id >> 10) & 0x3FF) * kChunk - 32768, static_cast<std::int32_t>(id & 0x3FF) * kChunk - 32768};
}

namespace detail {
inline std::size_t brick_of(std::int64_t key) noexcept {
    const auto k = static_cast<std::uint64_t>(key);
    return static_cast<std::size_t>(((k >> 35) & 7) | (((k >> 19) & 7) << 3) | (((k >> 3) & 7) << 6));
}
inline std::size_t place_in_brick(std::int64_t key) noexcept {
    const auto k = static_cast<std::uint64_t>(key);
    return static_cast<std::size_t>(((k >> 32) & 7) | (((k >> 16) & 7) << 3) | ((k & 7) << 6));
}
// The bricks of a chunk that hold something.
template <typename Brick>
struct Chunk {
    std::array<std::uint16_t, 512> at{};  // 0: none, else its place in `bricks`, counted from 1
    std::vector<Brick> bricks;
    std::size_t count = 0;                // cells that hold something
    const Brick* find(std::size_t brick) const noexcept { return at[brick] ? &bricks[at[brick] - 1u] : nullptr; }
    Brick* find(std::size_t brick) noexcept { return at[brick] ? &bricks[at[brick] - 1u] : nullptr; }
    Brick& get(std::size_t brick) {
        if (!at[brick]) bricks.emplace_back(), at[brick] = static_cast<std::uint16_t>(bricks.size());
        return bricks[at[brick] - 1u];
    }
    std::size_t bytes() const noexcept { return sizeof(*this) + bricks.capacity() * sizeof(Brick); }
};
}  // namespace detail

class KeySet {
public:
    using Brick = std::array<std::uint64_t, 8>;  // one word a layer: bit x | y << 3
    using Chunk = detail::Chunk<Brick>;

    explicit KeySet(memory::Category category = memory::Category::Points) : category_(category) {}
    KeySet(std::span<const std::int64_t> keys, memory::Category category = memory::Category::Points) : category_(category) { add(keys); }

    std::size_t size() const noexcept { return count_; }
    bool empty() const noexcept { return !count_; }
    bool contains(std::int64_t key) const noexcept {
        const auto found = chunks_.find(chunk_of(key));
        return found != chunks_.end() && has(*found->second, key);
    }
    static bool has(const Chunk& chunk, std::int64_t key) noexcept {
        const Brick* brick = chunk.find(detail::brick_of(key));
        const std::size_t place = detail::place_in_brick(key);
        return brick && ((*brick)[place >> 6] >> (place & 63) & 1u);
    }
    // How many were not there, or were; the keys need no order.
    std::size_t add(std::span<const std::int64_t> keys);
    std::size_t remove(std::span<const std::int64_t> keys);
    void clear();

    std::vector<ChunkId> chunks() const;          // sorted
    const Chunk* chunk(ChunkId id) const noexcept {
        const auto found = chunks_.find(id);
        return found == chunks_.end() ? nullptr : found->second.get();
    }
    // Calls f(key) for every voxel of a chunk.
    template <typename F>
    static void each(ChunkId id, const Chunk& chunk, F&& f) {
        const Cell corner = chunk_corner(id);
        for (std::size_t b = 0; b < 512; ++b) {
            const Brick* brick = chunk.find(b);
            if (!brick) continue;
            const Cell low = {corner[0] + static_cast<std::int32_t>(b & 7) * 8, corner[1] + static_cast<std::int32_t>((b >> 3) & 7) * 8, corner[2] + static_cast<std::int32_t>(b >> 6) * 8};
            const std::int64_t base = key_of(low);
            for (std::size_t z = 0; z < 8; ++z)
                for (std::uint64_t word = (*brick)[z]; word; word &= word - 1) {
                    const auto bit = static_cast<std::int64_t>(std::countr_zero(word));
                    f(base + ((bit & 7) << 32) + ((bit >> 3) << 16) + static_cast<std::int64_t>(z));
                }
        }
    }
    std::vector<std::int64_t> keys() const;       // sorted: a pass over everything, for saving and converting
    std::optional<std::pair<Cell, Cell>> bounds() const;  // lowest and highest cell
    std::size_t bytes() const noexcept { return booked_.bytes(); }

private:
    void book();
    std::unordered_map<ChunkId, std::unique_ptr<Chunk>> chunks_;
    std::size_t count_ = 0, held_ = 0;
    memory::Category category_;
    memory::Booking booked_;
};

// The class of each voxel (labels.VoxelLabels): a base layer, voted from points or read from a file, with edits on
// top. Which voxels a person changed stays known, so that points can take exactly those changes over.
class VoxelLabels {
public:
    VoxelLabels() = default;
    // `purity`: share of a voxel's points that agreed on its class; may be empty.
    VoxelLabels(std::vector<std::int64_t> keys, std::vector<std::uint16_t> cls, std::vector<float> purity = {});

    std::uint16_t get(std::int64_t key) const noexcept {
        const auto found = chunks_.find(chunk_of(key));
        if (found == chunks_.end()) return 0;
        const auto* brick = found->second->find(detail::brick_of(key));
        return brick ? (*brick)[detail::place_in_brick(key)] : std::uint16_t{0};
    }
    struct Old {
        std::int64_t key;
        std::uint16_t cls;
        bool edited;
    };
    // Gives voxels a class; returns what those that changed had before (what `put_back` takes).
    std::vector<Old> set(std::span<const std::int64_t> keys, std::uint16_t cls);
    void put_back(std::vector<Old>& old);         // trades places with what is there now

    bool any() const noexcept { return labeled_ > 0; }
    std::uint16_t base(std::int64_t key) const;
    // Voxels whose class differs from the base layer, sorted, and those whose points agreed less than `below`.
    std::vector<std::pair<std::int64_t, std::uint16_t>> edited() const;
    std::vector<std::int64_t> mixed(std::span<const std::int64_t> keys, double below) const;

private:
    using Brick = std::array<std::uint16_t, 512>;
    void write(std::int64_t key, std::uint16_t cls);
    void book();
    std::unordered_map<ChunkId, std::unique_ptr<detail::Chunk<Brick>>> chunks_;
    std::size_t labeled_ = 0;
    std::vector<std::int64_t> base_keys_;         // sorted
    std::vector<std::uint16_t> base_cls_;
    std::vector<float> purity_;
    KeySet edits_{memory::Category::Labels};
    memory::Booking booked_;
};

// Groups of voxels that touch by a face, an edge or a corner, of at most `largest` voxels: their keys, sorted, and how many.
std::pair<std::vector<std::int64_t>, std::size_t> islands(const KeySet& voxels, std::size_t largest);

}  // namespace mapbarber::maps
