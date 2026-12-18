// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/maps/key_set.hpp"

#include <algorithm>
#include <numeric>

namespace mapbarber::maps {

void KeySet::book() {
    if (booked_.bytes() != held_) booked_ = memory::Booking(category_, held_);
}

std::size_t KeySet::add(std::span<const std::int64_t> keys) {
    std::size_t fresh = 0;
    ChunkId last = 0;
    Chunk* chunk = nullptr;  // neighbours mostly lie in the same chunk
    for (const auto key : keys) {
        if (const ChunkId id = chunk_of(key); !chunk || id != last) {
            auto& owned = chunks_[id];
            if (!owned) owned = std::make_unique<Chunk>(), held_ += owned->bytes();
            chunk = owned.get(), last = id;
        }
        const std::size_t before = chunk->bricks.capacity(), place = detail::place_in_brick(key);
        auto& word = chunk->get(detail::brick_of(key))[place >> 6];
        held_ += (chunk->bricks.capacity() - before) * sizeof(Brick);
        const std::uint64_t bit = std::uint64_t{1} << (place & 63);
        if (word & bit) continue;
        word |= bit, ++chunk->count, ++count_, ++fresh;
    }
    if (fresh) book();
    return fresh;
}

std::size_t KeySet::remove(std::span<const std::int64_t> keys) {
    std::size_t gone = 0;
    for (const auto key : keys) {
        const auto found = chunks_.find(chunk_of(key));
        if (found == chunks_.end()) continue;
        Chunk& chunk = *found->second;
        Brick* brick = chunk.find(detail::brick_of(key));
        const std::size_t place = detail::place_in_brick(key);
        const std::uint64_t bit = std::uint64_t{1} << (place & 63);
        if (!brick || !((*brick)[place >> 6] & bit)) continue;
        (*brick)[place >> 6] &= ~bit, --count_, ++gone;
        if (!--chunk.count) held_ -= chunk.bytes(), chunks_.erase(found);
    }
    if (gone) book();
    return gone;
}

void KeySet::clear() { chunks_.clear(), count_ = held_ = 0, book(); }

std::vector<ChunkId> KeySet::chunks() const {
    std::vector<ChunkId> out;
    out.reserve(chunks_.size());
    for (const auto& [id, _] : chunks_) out.push_back(id);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::int64_t> KeySet::keys() const {
    std::vector<std::int64_t> out;
    out.reserve(count_);
    for (const auto& [id, chunk] : chunks_) each(id, *chunk, [&](std::int64_t key) { out.push_back(key); });
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<std::pair<Cell, Cell>> KeySet::bounds() const {
    if (empty()) return std::nullopt;
    Cell low = {INT32_MAX, INT32_MAX, INT32_MAX}, high = {INT32_MIN, INT32_MIN, INT32_MIN};
    for (const auto& [id, chunk] : chunks_)
        each(id, *chunk, [&](std::int64_t key) {
            const Cell c = cell_of(key);
            for (std::size_t a = 0; a < 3; ++a) low[a] = std::min(low[a], c[a]), high[a] = std::max(high[a], c[a]);
        });
    return std::pair(low, high);
}

// ---- labels

VoxelLabels::VoxelLabels(std::vector<std::int64_t> keys, std::vector<std::uint16_t> cls, std::vector<float> purity) {
    std::vector<std::size_t> order(keys.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return keys[a] < keys[b]; });
    base_keys_.reserve(keys.size()), base_cls_.reserve(keys.size()), purity_.reserve(purity.size());
    for (const auto k : order) {
        base_keys_.push_back(keys[k]), base_cls_.push_back(cls[k]);
        if (!purity.empty()) purity_.push_back(purity[k]);
        if (cls[k]) write(keys[k], cls[k]);
    }
    book();
}

void VoxelLabels::book() {
    std::size_t bytes = base_keys_.capacity() * 8 + base_cls_.capacity() * 2 + purity_.capacity() * 4;
    for (const auto& [_, chunk] : chunks_) bytes += chunk->bytes();
    booked_ = memory::Booking(memory::Category::Labels, bytes);
}

void VoxelLabels::write(std::int64_t key, std::uint16_t cls) {
    auto& chunk = chunks_[chunk_of(key)];
    if (!chunk) chunk = std::make_unique<detail::Chunk<Brick>>();
    if (!cls && !chunk->find(detail::brick_of(key))) return;
    auto& place = chunk->get(detail::brick_of(key))[detail::place_in_brick(key)];
    labeled_ += static_cast<std::size_t>(cls != 0) - static_cast<std::size_t>(place != 0);
    place = cls;
}

std::uint16_t VoxelLabels::base(std::int64_t key) const {
    const auto at = std::lower_bound(base_keys_.begin(), base_keys_.end(), key);
    return at != base_keys_.end() && *at == key ? base_cls_[static_cast<std::size_t>(at - base_keys_.begin())] : std::uint16_t{0};
}

std::vector<VoxelLabels::Old> VoxelLabels::set(std::span<const std::int64_t> keys, std::uint16_t cls) {
    std::vector<Old> before;
    for (const auto key : keys) {
        const auto was = get(key);
        if (was == cls) continue;
        const std::int64_t one[1] = {key};
        before.push_back({key, was, edits_.add(one) == 0});
        write(key, cls);
    }
    if (!before.empty()) book();
    return before;
}

void VoxelLabels::put_back(std::vector<Old>& old) {
    for (auto& entry : old) {
        const std::int64_t one[1] = {entry.key};
        const Old now{entry.key, get(entry.key), edits_.contains(entry.key)};
        write(entry.key, entry.cls);
        entry.edited ? edits_.add(one) : edits_.remove(one);
        entry = now;
    }
    book();
}

std::vector<std::pair<std::int64_t, std::uint16_t>> VoxelLabels::edited() const {
    std::vector<std::pair<std::int64_t, std::uint16_t>> out;
    for (const auto key : edits_.keys())
        if (const auto now = get(key); now != base(key)) out.emplace_back(key, now);
    return out;
}

std::vector<std::int64_t> VoxelLabels::mixed(std::span<const std::int64_t> keys, double below) const {
    std::vector<std::int64_t> out;
    if (purity_.empty()) return out;
    for (const auto key : keys) {
        const auto at = std::lower_bound(base_keys_.begin(), base_keys_.end(), key);
        if (at == base_keys_.end() || *at != key || edits_.contains(key)) continue;
        if (static_cast<double>(purity_[static_cast<std::size_t>(at - base_keys_.begin())]) < below) out.push_back(key);
    }
    return out;
}

// ---- islands

std::pair<std::vector<std::int64_t>, std::size_t> islands(const KeySet& voxels, std::size_t largest) {
    std::pair<std::vector<std::int64_t>, std::size_t> out;
    KeySet seen(memory::Category::Scratch);
    std::vector<std::int64_t> group, open;
    for (const auto id : voxels.chunks())
        KeySet::each(id, *voxels.chunk(id), [&](std::int64_t start) {
            const std::int64_t first[1] = {start};
            if (!seen.add(first)) return;
            group.clear(), open.assign(1, start);
            std::size_t size = 0;
            while (!open.empty()) {
                const std::int64_t key = open.back();
                open.pop_back();
                if (++size <= largest) group.push_back(key);
                const Cell c = cell_of(key);
                for (int dx = -1; dx <= 1; ++dx)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dz = -1; dz <= 1; ++dz) {
                            const Cell next = {c[0] + dx, c[1] + dy, c[2] + dz};
                            if (!(dx | dy | dz) || !in_range(next)) continue;
                            const std::int64_t one[1] = {key_of(next)};
                            if (voxels.contains(one[0]) && seen.add(one)) open.push_back(one[0]);
                        }
            }
            if (size > largest) return;
            ++out.second;
            out.first.insert(out.first.end(), group.begin(), group.end());
        });
    std::sort(out.first.begin(), out.first.end());
    return out;
}

}  // namespace mapbarber::maps
