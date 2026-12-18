// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/maps/octree_io.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <vector>

#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/memory/booking.hpp"
#include "mapbarber/memory/mapped_file.hpp"

namespace mapbarber::maps {

namespace fs = std::filesystem;

namespace {
const char* kDamaged = "the octree data ends early or is malformed; the file is truncated or damaged";

std::uint64_t spread(std::uint64_t v) noexcept {
    v = (v | (v << 32)) & 0x1F00000000FFFF;
    v = (v | (v << 16)) & 0x1F0000FF0000FF;
    v = (v | (v << 8)) & 0x100F00F00F00F00F;
    v = (v | (v << 4)) & 0x10C30C30C30C30C3;
    return (v | (v << 2)) & 0x1249249249249249;
}
std::uint64_t compact(std::uint64_t v) noexcept {
    v &= 0x1249249249249249;
    v = (v | (v >> 2)) & 0x10C30C30C30C30C3;
    v = (v | (v >> 4)) & 0x100F00F00F00F00F;
    v = (v | (v >> 8)) & 0x1F0000FF0000FF;
    v = (v | (v >> 16)) & 0x1F00000000FFFF;
    return (v | (v >> 32)) & 0x1FFFFF;
}
constexpr std::uint64_t cells_of(int level) noexcept { return std::uint64_t{1} << (3 * level); }

int payload_of(const std::string& tree_id) {
    if (tree_id == "OcTree" || tree_id == "OcTreeStamped") return 0;
    if (tree_id == "ColorOcTree") return 3;
    throw std::runtime_error("unsupported octree type: " + tree_id);
}

// Walks the node stream once, in the order it is stored in, which is Morton order.
struct Reader {
    std::span<const std::byte> data;
    std::size_t at = 0;
    int payload = 0;
    bool keep_occupied = false;  // also as leaves
    OctreeFile& out;
    std::vector<std::int64_t> keys;
    std::vector<std::uint64_t> bases;
    std::vector<std::uint8_t> levels, colours;
    std::vector<float> values;

    const std::byte* take(std::size_t bytes) {
        if (at + bytes > data.size()) throw std::runtime_error(kDamaged);
        return data.data() + std::exchange(at, at + bytes);
    }
    void leaf(std::uint64_t base, int level, float value, const std::byte* colour) {
        const bool occupied = value > 0.0f;
        if (occupied) {
            if (keys.size() + cells_of(level) > kMaxExpandedCells) throw std::runtime_error("occupied volume is too large to edit at this resolution");
            for (std::uint64_t c = 0; c < cells_of(level); ++c) keys.push_back(key_of_morton(base + c));
        } else {
            out.free_cells += cells_of(level);
        }
        if (occupied && !keep_occupied) return;
        bases.push_back(base), levels.push_back(static_cast<std::uint8_t>(level)), values.push_back(value);
        for (int c = 0; c < payload; ++c) colours.push_back(static_cast<std::uint8_t>(colour[c]));
    }
    void binary(std::uint64_t base, int level) {
        if (level == 0) throw std::runtime_error(kDamaged);
        std::uint16_t states;
        std::memcpy(&states, take(2), 2);
        for (unsigned octant = 0; octant < 8; ++octant) {
            const unsigned state = (states >> (2 * octant)) & 3u;
            const std::uint64_t child = base + octant * cells_of(level - 1);
            if (state == 3) binary(child, level - 1);
            else if (state) leaf(child, level - 1, state == 2 ? kOccupiedLogOdds : kFreeLogOdds, nullptr);
        }
    }
    void full(std::uint64_t base, int level) {
        const std::byte* node = take(static_cast<std::size_t>(5 + payload));
        float value;
        std::memcpy(&value, node, 4);
        const auto mask = static_cast<unsigned>(node[4 + payload]);
        if (!mask) return leaf(base, level, value, node + 4);
        if (level == 0) throw std::runtime_error(kDamaged);
        for (unsigned octant = 0; octant < 8; ++octant)
            if (mask >> octant & 1u) full(base + octant * cells_of(level - 1), level - 1);
    }
};

template <typename T>
memory::Buffer<T> held(const std::vector<T>& from, memory::Category category) {
    auto out = memory::Buffer<T>::uninitialized(from.size(), category);
    std::copy(from.begin(), from.end(), out.begin());
    return out;
}

struct Node {
    float value;
    std::array<std::uint8_t, 3> colour;
    bool leaf;
};

// Writes the tree over sorted cells and free leaves from the top: children first need their parent's place, so it is
// kept free and filled in afterwards; eight equal leaves take their parent's place instead.
struct Builder {
    const std::vector<std::uint64_t>& cells;     // Morton codes, sorted
    const Leaves* leaves;
    const std::vector<std::uint32_t>& free;      // rows of the free leaves
    bool full, coloured;
    std::string body;
    std::size_t nodes = 0;
    std::size_t source = 0;                      // leaf of the file the last cell came from

    Node cell(std::uint64_t code) {
        Node out{kOccupiedLogOdds, {255, 255, 255}, true};
        if (!full || !leaves) return out;
        while (source + 1 < leaves->size() && leaves->bases[source + 1] <= code) ++source;  // cells come in rising order
        if (leaves->size() && leaves->bases[source] <= code && code < leaves->bases[source] + cells_of(leaves->levels[source]) && leaves->values[source] > 0.0f)
            out = of_leaf(source);
        return out;
    }
    Node of_leaf(std::size_t row) const {
        Node out{full ? leaves->values[row] : kFreeLogOdds, {255, 255, 255}, true};
        if (coloured) std::copy_n(&leaves->colours[3 * row], 3, out.colour.begin());
        return out;
    }
    void store(std::size_t place, const Node& node, unsigned bits) {
        if (full) {
            std::memcpy(&body[place], &node.value, 4);
            if (coloured) std::memcpy(&body[place + 4], node.colour.data(), 3);
            body[place + (coloured ? 7 : 4)] = static_cast<char>(bits);
        } else {
            const auto word = static_cast<std::uint16_t>(bits);
            std::memcpy(&body[place], &word, 2);
        }
    }
    std::size_t record(bool leaf) const { return full ? (coloured ? 8u : 5u) : leaf ? 0u : 2u; }
    Node finish(const Node& node) {
        const std::size_t place = body.size();
        body.resize(place + record(true)), ++nodes;
        if (full) store(place, node, 0);
        return node;
    }
    bool covers(std::size_t f, int level) const { return leaves->levels[free[f]] >= level; }

    Node build(std::uint64_t base, int level, std::size_t a, std::size_t b, std::size_t c, std::size_t d) {
        if (a == b && d - c == 1 && covers(c, level)) return finish(of_leaf(free[c]));
        if (level == 0) return finish(cell(cells[a]));
        const std::size_t place = body.size(), before = nodes;
        body.resize(place + record(false)), ++nodes;
        const bool wide = d - c == 1 && covers(c, level);  // a free leaf with occupied cells in it: split
        Node top{-INFINITY, {}, false}, first{};
        bool same = true;
        unsigned bits = 0, children = 0, sum[3] = {0, 0, 0};
        for (unsigned octant = 0; octant < 8; ++octant) {
            const std::uint64_t from = base + octant * cells_of(level - 1), to = from + cells_of(level - 1);
            const auto b2 = static_cast<std::size_t>(std::lower_bound(cells.begin() + static_cast<std::ptrdiff_t>(a), cells.begin() + static_cast<std::ptrdiff_t>(b), to) - cells.begin());
            std::size_t d2 = wide ? d : c;
            if (!wide)
                while (d2 < d && leaves->bases[free[d2]] < to) ++d2;
            if (b2 > a || d2 > c) {
                const Node child = build(from, level - 1, a, b2, c, d2);
                if (!children++) first = child;
                same = same && child.leaf && child.value == first.value && (!coloured || child.colour == first.colour);
                top.value = std::max(top.value, child.value);
                for (std::size_t k = 0; k < 3; ++k) sum[k] += child.colour[k];
                bits |= full ? 1u << octant : (child.leaf ? (child.value > 0.0f ? 2u : 1u) : 3u) << (2 * octant);
            }
            a = b2;
            if (!wide) c = d2;
        }
        if (same && children == 8) {
            body.resize(place), nodes = before;
            return finish(first);
        }
        for (std::size_t k = 0; k < 3; ++k) top.colour[k] = static_cast<std::uint8_t>(sum[k] / children);
        store(place, top, bits);
        return top;
    }
};

void write(const fs::path& path, std::span<const std::int64_t> keys, double resolution, const Leaves* leaves, bool full) {
    std::vector<std::uint64_t> cells(keys.size());
    std::transform(keys.begin(), keys.end(), cells.begin(), morton);
    std::sort(cells.begin(), cells.end());
    const memory::Booking booked(memory::Category::Scratch, cells.size() * sizeof(std::uint64_t));
    std::vector<std::uint32_t> free;
    if (leaves)
        for (std::size_t row = 0; row < leaves->size(); ++row)
            if (leaves->values[row] <= 0.0f) free.push_back(static_cast<std::uint32_t>(row));
    Builder builder{cells, leaves, free, full, full && leaves && !leaves->colours.empty(), {}};
    if (!cells.empty() || !free.empty()) {
        const Node root = builder.build(0, kTreeDepth, 0, cells.size(), 0, free.size());
        (void)root;
    }
    char res[40];
    std::string size(res, std::to_chars(res, res + sizeof res, resolution).ptr);
    if (size.find_first_not_of("-0123456789") == std::string::npos) size += ".0";  // as Python writes a float
    io::write_replacing(path, [&](std::ostream& out) {
        out << (full ? "# Octomap OcTree file" : "# Octomap OcTree binary file") << "\n# (written by MapBarber)\nid " << (full && leaves ? leaves->tree_id : "OcTree")
            << "\nsize " << builder.nodes << "\nres " << size << "\ndata\n";
        out.write(builder.body.data(), static_cast<std::streamsize>(builder.body.size()));
        if (!out) throw std::runtime_error("cannot write the octree " + path.string());
    });
}
}  // namespace

std::uint64_t morton(std::int64_t key) noexcept {
    const auto k = static_cast<std::uint64_t>(key);
    return spread((k >> 32) & 0xFFFF) | (spread((k >> 16) & 0xFFFF) << 1) | (spread(k & 0xFFFF) << 2);
}
std::int64_t key_of_morton(std::uint64_t code) noexcept {
    return static_cast<std::int64_t>((compact(code) << 32) | (compact(code >> 1) << 16) | compact(code >> 2));
}

bool Leaves::has_free() const noexcept { return std::any_of(values.begin(), values.end(), [](float v) { return v <= 0.0f; }); }
bool Leaves::graded() const noexcept { return std::any_of(values.begin(), values.end(), [](float v) { return v != (v <= 0.0f ? kFreeLogOdds : kOccupiedLogOdds); }); }

OctreeFile read_octree(const fs::path& path) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("cannot open " + path.string());
    const auto file = memory::MappedFile::open(path);
    const auto bytes = file.bytes();
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const bool binary = text.rfind("# Octomap OcTree binary file", 0) == 0;
    if (!binary && text.rfind("# Octomap OcTree file", 0) != 0) throw std::runtime_error(path.string() + " is not an OctoMap file");
    std::map<std::string, std::string, std::less<>> fields;
    std::size_t at = 0;
    for (;;) {
        const auto end = text.find('\n', at);
        if (end == std::string_view::npos) throw std::runtime_error("not an OctoMap file: missing 'data' marker");
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
        if (line == "data") break;
        if (line.empty() || line[0] == '#') continue;
        const auto space = line.find(' ');
        fields[std::string(line.substr(0, space))] = space == std::string_view::npos ? "" : std::string(line.substr(space + 1));
    }
    OctreeFile out;
    const auto res = fields.find("res");
    if (res == fields.end() || std::from_chars(res->second.data(), res->second.data() + res->second.size(), out.resolution).ec != std::errc() || !(out.resolution > 0))
        throw std::runtime_error(kDamaged);
    out.tree_id = binary || !fields.count("id") ? "OcTree" : fields["id"];
    Reader reader{bytes.subspan(at), 0, payload_of(out.tree_id), !binary, out, {}, {}, {}, {}, {}};
    const std::size_t record = binary ? 2 : static_cast<std::size_t>(5 + reader.payload);
    if (reader.data.size() >= record) {
        binary ? reader.binary(0, kTreeDepth) : reader.full(0, kTreeDepth);
        if (reader.data.size() - reader.at >= record) throw std::runtime_error(kDamaged);  // more nodes than the tree has
    }
    std::sort(reader.keys.begin(), reader.keys.end());
    out.occupied = held(reader.keys, memory::Category::Points);
    out.leaves.bases = held(reader.bases, memory::Category::Points), out.leaves.levels = held(reader.levels, memory::Category::Points);
    out.leaves.values = held(reader.values, memory::Category::Points), out.leaves.colours = held(reader.colours, memory::Category::Points);
    out.leaves.tree_id = out.tree_id;
    return out;
}

void write_bt(const fs::path& path, std::span<const std::int64_t> keys, double resolution, const Leaves* leaves) { write(path, keys, resolution, leaves, false); }
void write_ot(const fs::path& path, std::span<const std::int64_t> keys, double resolution, const Leaves* leaves) { write(path, keys, resolution, leaves, true); }

}  // namespace mapbarber::maps
