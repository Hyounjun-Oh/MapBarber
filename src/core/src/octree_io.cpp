#include "mapbarber/maps/octree_io.hpp"

#include <octomap/ColorOcTree.h>
#include <octomap/OcTree.h>
#include <octomap/OcTreeStamped.h>

#include <algorithm>
#include <charconv>
#include <string_view>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "mapbarber/io/safe_write.hpp"

namespace mapbarber::maps {

namespace fs = std::filesystem;

namespace {
const char* kDamaged = "the octree file is damaged or cut short";

std::int64_t pack(const octomap::OcTreeKey& key, unsigned dx, unsigned dy, unsigned dz) {
    return (static_cast<std::int64_t>(key[0] + dx) << 32) | (static_cast<std::int64_t>(key[1] + dy) << 16) |
           static_cast<std::int64_t>(key[2] + dz);
}

// Every leaf: occupied ones are expanded to finest-level keys, free ones only counted.
// `binary` trees hold only states (the reader sets the clamping values); full trees are occupied above 0 log-odds,
// as the Python version decides (octomap itself uses >= its threshold).
template <class Tree>
void collect(const Tree& tree, bool binary, OctreeFile& out) {
    const unsigned depth = tree.getTreeDepth();
    std::vector<std::int64_t> keys;
    for (auto it = tree.begin_leafs(), end = tree.end_leafs(); it != end; ++it) {
        const bool occupied = binary ? tree.isNodeOccupied(*it) : it->getLogOdds() > 0.0f;
        const unsigned span = 1u << (depth - it.getDepth());
        const std::uint64_t cells = static_cast<std::uint64_t>(span) * span * span;
        if (!occupied) {
            out.free_cells += cells;
            continue;
        }
        if (keys.size() + cells > kMaxExpandedCells)
            throw std::runtime_error("the octree holds more than 150 million occupied cells at full resolution");
        const octomap::OcTreeKey corner = it.getIndexKey();
        for (unsigned x = 0; x < span; ++x)
            for (unsigned y = 0; y < span; ++y)
                for (unsigned z = 0; z < span; ++z) keys.push_back(pack(corner, x, y, z));
    }
    std::sort(keys.begin(), keys.end());
    out.occupied = memory::Buffer<std::int64_t>::uninitialized(keys.size(), memory::Category::Points);
    std::copy(keys.begin(), keys.end(), out.occupied.begin());
}

std::string first_line(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string line;
    std::getline(in, line);
    return line;
}
}  // namespace

OctreeFile read_octree(const fs::path& path) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("cannot open " + path.string());
    OctreeFile out;
    const std::string head = first_line(path);
    if (head.rfind("# Octomap OcTree binary file", 0) == 0) {
        octomap::OcTree tree(0.1);
        std::ifstream in(path, std::ios::binary);
        if (!tree.readBinary(in) || in.bad()) throw std::runtime_error(kDamaged);
        // readBinary accepts a stream that ends early; the header's node count says how much there should be.
        if (in.fail() && !in.eof()) throw std::runtime_error(kDamaged);
        out.resolution = tree.getResolution();
        out.tree_id = "OcTree";
        collect(tree, true, out);
        return out;
    }
    if (head.rfind("# Octomap OcTree file", 0) != 0) throw std::runtime_error(path.string() + " is not an OctoMap file");
    std::ifstream in(path, std::ios::binary);
    std::unique_ptr<octomap::AbstractOcTree> tree(octomap::AbstractOcTree::read(in));
    if (!tree) throw std::runtime_error(kDamaged);
    out.resolution = tree->getResolution();
    out.tree_id = tree->getTreeType();
    if (auto* plain = dynamic_cast<octomap::OcTree*>(tree.get())) collect(*plain, false, out);
    else if (auto* stamped = dynamic_cast<octomap::OcTreeStamped*>(tree.get())) collect(*stamped, false, out);
    else if (auto* colour = dynamic_cast<octomap::ColorOcTree*>(tree.get())) collect(*colour, false, out);
    else throw std::runtime_error("unsupported octree type: " + out.tree_id);
    return out;
}

void write_bt(const fs::path& path, std::span<const std::int64_t> keys, double resolution) {
    octomap::OcTree tree(resolution);
    for (const std::int64_t packed : keys) {
        const octomap::OcTreeKey key(static_cast<octomap::key_type>((packed >> 32) & 0xFFFF),
                                     static_cast<octomap::key_type>((packed >> 16) & 0xFFFF),
                                     static_cast<octomap::key_type>(packed & 0xFFFF));
        tree.setNodeValue(key, 3.5f);
    }
    tree.toMaxLikelihood();
    tree.prune();
    // The header as the Python version writes it (resolution as the shortest decimal that reads back the same);
    // the node data is liboctomap's own encoding.
    char res[32];
    const auto end = std::to_chars(res, res + sizeof res, resolution).ptr;
    io::write_replacing(path, [&](std::ostream& out) {
        out << "# Octomap OcTree binary file\n# (written by MapBarber)\nid OcTree\nsize " << tree.size() << "\nres "
            << std::string_view(res, static_cast<std::size_t>(end - res)) << "\ndata\n";
        tree.writeBinaryData(out);
        if (!out) throw std::runtime_error("cannot write the octree " + path.string());
    });
}

}  // namespace mapbarber::maps
